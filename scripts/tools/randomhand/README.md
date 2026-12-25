# randomhand -- somebody plays, for hours

`melonds-hand.patch` gives melonDS a hand that presses the console's buttons by chance: with habits, so that it gets
around, and with a seed, so that what it finds can be repeated. `scripts/tools/random_hand.py` writes its habits,
starts it on a play ROM (no walk, no lab input: the ROM a player has) and reads its log.

```powershell
python scripts\tools\random_hand.py run play-1225a 1-8 --minutes 60
python scripts\tools\random_hand.py run play-1225a 1 --minutes 30 --round vs
python scripts\tools\random_hand.py report builds\randomhand\*.log --elf builds\play-1225a\smash64ds.elf
```

The first is eight sessions of an hour of the console's time, through everything a player can reach; the PC takes about
two thirds of that for each. `--round vs` is an evening of matches: title, VS, the selects, a match, Results, and again.
Each session begins with a card of its own without a save, and at its end the game is started once more: the save it
left must be read. Files are in `builds/randomhand/SEED.*`; the sessions run through the emulator places of `bench.py`,
one at a time.

## What counts as a find

- **It ends the run** (after ten more seconds, with a picture of both screens): the freeze report, a fatal exception,
  the arena full, `3D CHIP STOPPED`, `CARD READ ERROR`, a save that could not be written.
- **It is written down:** a counter of the game that says something failed, was refused or did not fit (every
  `gNds...FailCount` and its like that the ELF has), a picture that stands still for 15 seconds in a match that is not
  paused, a scene that is not left for long (`SCENES`), libc's heap smaller for good at the start of a scene, music that
  plays for ten seconds without new data from the card.
- **To be looked at:** a sound that plays for 45 seconds from the same place in memory: one that nobody ended. (The music
  goes out piece by piece and is never among them.)

A line says `FIND name in scene, how often; first: which log, value, refresh, step`, and for a counter by which ways the
program came to raise it. The emulator reads them from the stack at that very store, so an address left there by an
earlier call can be among them. `KNOWN` in the script names counters that count what is no fault, `HARMLESS` the ways
that are none.

The same seed with the same ROM, habits and emulator is the same run, to the refresh: give it `--minutes` up to there
and look, or a debugger. `SEED.log.REFRESH.NAME.raw` is a picture of both screens (256 x 384, four bytes a point, blue
first) at the first three finds of a name.

The report's first lines say what the hours are worth: which of the game's scenes it has seen, how often and for how
long, and for each row of a menu, rule, stage and fighter which values it had.

`--time ndsRelocGetMotionClip,...` adds what functions of the program cost while somebody plays: scene by scene the
calls, the ticks of each (with all it calls and what interrupts it), the longest one, the most in one refresh and the
average of a refresh. A refresh is 560,190 ticks.

## The hand

What it does where is in `random_hand.py` (`MENU`, `SELECT`, `FIGHT`, ..., and `VERSUS` for `--round vs`): a weight,
a name and steps like `S:3-4,-:20-90,ABLR:6-20`, which is START, a while of nothing, and the four buttons that end a
paused match. `Hand.h` in the patch explains the lines. A change of the habits is another hand: its seeds are other runs.

It reads the game's words between two refreshes, sometimes while a cache line is just being filled, and then gets
another's. So it believes a word when two of the last three readings agree.

## Making it

The patch goes on top of `../gpucheck/`'s two (the README there has the commands), and the finished exe to
`D:\Stuff\DevFolder\Recomps_DS\melonDS-gpucheck\release\`; without `MELONDS_HAND` in the environment it is the emulator of those two.
`test_random_hand.py` takes `Hand.h` out of the patch and lets it play a console of a few words of memory (`player.cpp`).
