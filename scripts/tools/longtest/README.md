# longtest -- the full test before a release

`release_test.py` plays a release's four ROMs for hours, by itself: the 1P Game, both boards and Training with every
fighter, a match on every stage, half-hour matches, linked consoles with and without lost packets, and three hours of
random buttons. It is for a release on `dev`; while working, `../quick_tests.py` and one short match are enough.

```powershell
$b = 'D:\...\builds'
python scripts\tools\longtest\release_test.py --walk $b\walk-R --net $b\net-R --gate $b\gate-R --play $b\play-R
```

`summary.txt` in `builds/longtest/ROMS/` gets a line for each job as it ends: `ok`, or `LOOK` and why. The same command
again does only what is left and what was not clean; one rebuilt ROM and everything starts afresh. A file `stop` in that
folder ends it behind the running jobs. `--only camp,vs` plays some groups, `--list` shows every command: each one can be
run alone.

| Tool | What it plays | Bad is |
| --- | --- | --- |
| `modes.py` | the 1P Game to the picture behind the credits, the boards, Training, matches in a row through the menus | a crash, a full heap, a list not drawn, a card that refuses, a byte written to video memory, a battle below 55 pictures a second, a stage of the 1P Game that is lost too often, a mode without an end |
| `soak.py` | one long match with every item, automatic pacing | a crash, a list not drawn, no Results; it counts every late picture (`--late FILE` names them) |
| `linked.py` | two to four consoles in the wireless lab's matches | digests that differ, a match broken off, fewer matches than asked for |
| `../bench.py` | a match on each stage | a fighter whom nobody hurts, more than five pictures in a hundred late (the owner: P95 required, P97 preferred, P99 if it is cheap), a list not drawn |
| `../random_hand.py` | anything a player can reach | its finds ([README](../randomhand/README.md)) |

In the 1P Game a level-9 computer player fights for the player, and every enemy but Master Hand begins at 300%: a hit ends
him, but it has to land. Until 31 December 2026 the walk took the enemies out by itself, and all campaigns came through a
release in which hardly an attack hit Giant Donkey Kong.

All but the last run on the emulator that watches the game itself ([../watch](../watch/README.md)): it saves the numbers
at the right moment without a debugger, and the game plays the same frames as with one. `watching.py` makes its lists: a
value is named as C names it, `gSCManagerBattleState->gkind` too.

What it does not test: a real DS. Its picture, sound, card and radio are only like the emulator's.
