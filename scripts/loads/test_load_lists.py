"""scripts/nds_load_lists.py and the sorting of scripts/tools/record_loads.py."""
from pathlib import Path
import random
import struct
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "scripts/tools")]
import nds_load_lists as tool  # noqa: E402
import record_loads  # noqa: E402


def rom(files: dict[str, int], gap: int = 0) -> tuple[bytes, dict[str, tuple[int, int]]]:
    """A ROM with these files (path: bytes) in this order, and where they lie."""
    names = sorted(files)
    tree: dict = {}
    for name in names:
        at = tree
        *folders, leaf = name.split("/")
        for folder in folders:
            at = at.setdefault(folder, {})
        at[leaf] = None
    folders: list[dict] = []
    ids: dict[str, int] = {}
    tables: list[tuple[bytes, int]] = []

    def walk(node: dict, prefix: str) -> int:
        index = len(folders)
        folders.append(node)
        tables.append((b"", 0))
        first, body = len(ids), b""
        for leaf in [k for k, v in node.items() if v is None]:
            ids[prefix + leaf] = len(ids)
            body += bytes([len(leaf)]) + leaf.encode()
        for folder in [k for k, v in node.items() if v is not None]:
            body += bytes([0x80 | len(folder)]) + folder.encode() + struct.pack("<H", 0xF000 | walk(node[folder], f"{prefix}{folder}/"))
        tables[index] = (body + b"\0", first)
        return index

    walk(tree, "")
    fnt, at = b"", 8 * len(folders)
    for body, first in tables:
        fnt += struct.pack("<IHH", at, first, 0xF000)
        at += len(body)
    fnt += b"".join(body for body, _ in tables)
    place, at = {}, 0x4000
    for name, size in files.items():
        place[name] = (at, at + size)
        at += -(-size // 512) * 512 + gap
    data = bytearray(at)
    struct.pack_into("<4I", data, 0x40, 0x400, len(fnt), 0x3000, 8 * len(ids))
    data[0x400:0x400 + len(fnt)] = fnt
    for name, i in ids.items():
        struct.pack_into("<2I", data, 0x3000 + 8 * i, *place[name])
    return bytes(data), place


def lists_in(data: bytes) -> dict[int, list[tuple[int, int, int]]]:
    words = struct.unpack(f"<{len(data) // 4}I", data[:len(data) // 4 * 4])
    assert words[0] == tool.MAGIC
    out = {}
    for head in words[tool.HEAD:tool.HEAD + words[4]]:
        at = head & 0xFFFF
        rows = words[at + 1:at + 1 + words[at]]
        # Short ones are read with one sector.
        assert words[at] > 127 or at // 128 == (at + words[at]) // 128
        out[head >> 16] = [(row >> 27, row & 0x7FFFF, row >> 19 & 0xFF) for row in rows]
    return out


TEXT = """
# a comment
turns 3
[scene 22]
0 a/one
0 a/two           # behind it in the ROM
2 a/big 1024 300000
[stage 4 hyrule]
1 b/map 512 100
[content 9 crash]
3 c/pack 0 20000
3 c/gone
1 c/fighter
[content 19 ike]
1 c/ike
"""


def test_rows_are_the_places_in_this_rom():
    files = {"a/one": 700, "a/two": 512, "a/big": 400000, "b/map": 5000, "c/pack": 30000, "c/fighter": 9000,
             "loads.bin": 2048, "names.bin": 512}
    data, place = rom(files)
    start, filled, gone = tool.filled(data, tool.Lists(TEXT))
    assert start == place["loads.bin"][0] and len(filled) == 2048
    assert struct.unpack_from("<5I", filled) == (tool.MAGIC, start // 512, len(files), 8, 3)
    sector = {name: at[0] // 512 for name, at in place.items()}
    found = lists_in(filled)
    # Two files that lie together are one row, a large one is several, a part is whole sectors.
    assert found[0x116] == [(0, sector["a/one"], 3), (2, sector["a/big"] + 2, 255), (2, sector["a/big"] + 257, 255),
                            (2, sector["a/big"] + 512, 76)]
    assert found[0x204] == [(1, sector["b/map"] + 1, 1)]
    # The phases are in order whatever the text's is, and where they take turns a row is small.
    assert found[0x409] == [(1, sector["c/fighter"], 18), (3, sector["c/pack"], 8), (3, sector["c/pack"] + 8, 8),
                            (3, sector["c/pack"] + 16, 8), (3, sector["c/pack"] + 24, 8), (3, sector["c/pack"] + 32, 8)]
    # What is not in this ROM is left out, a whole list too.
    assert gone == 2 and 0x413 not in found


def test_the_names_come_before_the_files_that_need_them():
    files = {"a/one": 700, "a/two": 512, "b/map": 5000, "names.bin": 17 * 512, "loads.bin": 2048}
    data, place = rom(files)
    _, filled, gone = tool.filled(data, tool.Lists("""
[scene 22]
0 a/one
0 a/two
1 b/map 512 100
1 a/one
3 b/map 2048 512
"""))
    sector = {name: at[0] // 512 for name, at in place.items()}
    page = lambda path: sector["names.bin"] + 1 + tool.page_of(path, 16)  # noqa: E731
    pages = sorted({page("a/one"), page("a/two")})
    want = [(0, at, 1) for at in pages] + [(0, sector["a/one"], 3)]
    want += [] if page("b/map") in pages else [(1, page("b/map"), 1)]
    # Each page once, and none before a file that has been open.
    want += [(1, sector["b/map"] + 1, 1), (1, sector["a/one"], 2), (3, sector["b/map"] + 4, 1)]
    assert lists_in(filled)[0x116] == want and gone == 0


def test_a_stale_text_never_stops_a_build(tmp_path, monkeypatch, capsys):
    folder = tmp_path / "nitrofs"
    (folder / "a").mkdir(parents=True)
    (folder / "a/one").write_bytes(bytes(700))
    text = tmp_path / "lists.txt"
    text.write_text("[scene 22]\n0 a/one\n0 a/one 5000 10\n1 a/none\n1 a/one 512 90000\n")
    run = lambda *args: (monkeypatch.setattr("sys.argv", ["x", *map(str, args), "--lists", str(text)]), tool.main())[1]  # noqa: E731
    assert run("--reserve", folder) == 0
    reserved = (folder / "loads.bin").read_bytes()
    assert len(reserved) % 512 == 0 and set(reserved) == {0xFF}
    data, place = rom({"a/one": 700, "loads.bin": len(reserved)})
    path = tmp_path / "game.nds"
    path.write_bytes(data)
    assert run(path, "--check") == 1
    capsys.readouterr()
    assert run(path) == 0
    assert "2 do not fit this ROM" in capsys.readouterr().out
    assert run(path, "--check") == 0
    first = place["a/one"][0] // 512
    assert lists_in(path.read_bytes()[place["loads.bin"][0]:place["loads.bin"][1]])[0x116] == [(0, first, 2), (1, first + 1, 1)]
    # A row that cannot be read is another matter: somebody typed it.
    for bad in ("9 a/one", "[scene]", "[scene 22]\n40 a/one", "[scene 22]\n0 a/one 5", "[scene 22]\n[scene 22]", "turns x"):
        text.write_text(bad)
        with pytest.raises(SystemExit):
            run(path)


def test_what_is_reserved_is_always_enough():
    chance = random.Random(5)
    for _ in range(60):
        files = {f"d{i % 7}/f{i}": chance.randrange(1, 200000) for i in range(chance.randrange(5, 90))}
        lines = ["turns " + " ".join(str(p) for p in range(32) if chance.random() < .3)]
        for key in range(chance.randrange(1, 20)):
            lines.append(f"[content {key}]")
            for _ in range(chance.randrange(0, 90)):
                name = chance.choice(list(files))
                start = chance.randrange(files[name] + 900)
                lines.append(f"{chance.randrange(12)} {name}" + ("" if chance.random() < .5 else f" {start} {chance.randrange(1, 9000)}"))
        lists = tool.Lists("\n".join(lines))
        made = {}
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            for name, size in files.items():
                (Path(tmp) / name).parent.mkdir(exist_ok=True)
                (Path(tmp) / name).write_bytes(bytes(size))
            tool.reserve(Path(tmp), lists)
            made = (Path(tmp) / "loads.bin").stat().st_size
        order = list(files)
        chance.shuffle(order)
        data, _ = rom({**{name: files[name] for name in order}, "loads.bin": made, "names.bin": 512 * chance.choice((1, 17, 129))},
                      gap=chance.choice((0, 0, 512, 5120)))
        tool.filled(data, lists)


def test_the_text_of_this_tree(capsys):
    """The lists are readable, and their files are still what the staging makes, as far as it is here."""
    lists = tool.Lists(tool.LISTS.read_text(encoding="utf-8"))
    header = tool.LISTS.read_text(encoding="utf-8")
    assert "record_loads.py" in header
    for key, rows in lists.rows.items():
        assert all(path and not path.startswith("/") for _, path, _, _ in rows), hex(key)


def test_a_files_sectors_stay_together():
    rank = {("a", 0): 0, ("b", 0): 1, ("a", 1): 2, ("b", 1): 3, ("c", 0): 4, ("a", 2): 200, ("c", 1): 4}
    units = list(rank)
    assert record_loads.together(units, rank) == [("a", 0), ("a", 1), ("b", 0), ("b", 1), ("c", 0), ("c", 1), ("a", 2)]
    chance = random.Random(3)
    for _ in range(50):
        rank = {(f"f{chance.randrange(9)}", s): chance.randrange(400) for s in range(120)}
        assert sorted(record_loads.together(list(rank), rank)) == sorted(rank)


def test_the_recorder_finds_whose_a_file_is():
    """A made-up game whose lists are known: whatever the matches, the recorder tells them back."""
    fighters = [("kind", i, i, name) for i, name in enumerate(record_loads.KINDS)] + [
        ("content", i, i % 12, f"c{i}") for i in range(1, 20)]
    stages = {i: f"s{i}" for i in range(16)}
    plan = record_loads.matches(fighters, stages)
    fours = [who for _, who in plan if len(set(who)) == 4]
    seen = [f for who in fours for f in who]
    assert min(seen.count(f) for f in fighters) >= 3
    pairs = [frozenset((a, b)) for who in fours for a in who for b in who if a != b]
    assert max(pairs.count(p) for p in set(pairs)) == 2         # each counted from both sides: once
    # And those with only two, each time another one beside Mario or Fox.
    twos = [who for _, who in plan if len(set(who)) == 2]
    assert len(twos) == 4 and len(plan) == len(fours) + 4 and len({who[1] for who in twos}) == 4
    assert [who[0][3] for who in twos] == ["mario", "fox", "mario", "fox"]
    found, keys = {}, {}
    chance = random.Random(1)
    for i, (stage, who) in enumerate(plan):
        name = f"m{i}"
        reads = [("start", 0), ("start", 1), (f"stage{stage}", 0), (f"stage{stage}", 1), ("middle", 0)]
        for f in who:
            reads += [(f"body-{f[3]}", s) for s in range(4)]
            if f[2] in (1, 5):
                reads.append(("shared-by-two-kinds", 0))
        reads += [("after", 0), (f"late-{stage}", 0)]
        for s in range(6):
            reads += [(f"pack-{f[3]}", s) for f in who]
        if len(set(who)) == 2:
            reads += [(f"motions-{f[3]}", 0) for f in who if f[3] in ("mario", "fox")]
        reads += [("end", 0), (f"chance{chance.randrange(10 ** 9)}", 0)]
        found[name] = list(dict.fromkeys(reads))
        for key in record_loads.owners(stage, who):
            keys.setdefault(key, set()).add(name)
    lists = record_loads.whose(found, keys)
    assert lists["motions-mario", 0] == ["pair 0"] and lists["motions-fox", 0] == ["pair 1"]
    assert lists["middle", 0] == ["scene 22"] and lists["stage3", 1] == ["stage 3"] and lists["body-c7", 2] == ["content 7"]
    assert all(not owners for (path, _), owners in lists.items() if path.startswith("chance"))
    want = {f"{f[0]} {f[1]}" for f in fighters if f[2] in (1, 5)}
    assert set(lists["shared-by-two-kinds", 0]) == want
    rows, turns = record_loads.arrange(found, keys, lists, "scene 22")
    phases = lambda owner: {path: p for p, units in rows[owner].items() for path, _ in units}  # noqa: E731
    scene, stage, one = phases("scene 22"), phases("stage 3"), phases("content 7")
    assert scene["start"] < stage["stage3"] < scene["middle"] < one["body-c7"] < scene["after"] < stage["late-3"] < scene["end"]
    assert scene["after"] < one["pack-c7"] < scene["end"] and turns == [one["pack-c7"]]
    assert [s for path, s in rows["content 7"][one["body-c7"]] if path == "body-c7"] == [0, 1, 2, 3]
