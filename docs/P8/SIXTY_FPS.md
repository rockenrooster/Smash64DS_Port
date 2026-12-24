# From 30 to 60 pictures a second (December 2026)

The version released on 2026-12-19 showed a match at 30 pictures a second, two
logic ticks in each. Since then a match runs at 60, one tick a picture, also with four
players. How it works today is in [HOW_IT_WORKS.md](../HOW_IT_WORKS.md) (Timing, the frame
queue); this page keeps the way there: what it brought, what did not help, and the rules
that came out of it. Ticks are those of the DS's 33.5 MHz timer; one refresh is 560,190.

## Where it stands

Eight matches of four computer players, from their first picture on, at automatic pacing on
the timing-accurate emulator (`bench.py --set gNdsBattlePace=0`):

| State | Pictures longer than a refresh |
| --- | --- |
| 12-21, 60 where a frame fits (`dd1c6b315ac`) | four players on Dream Land: 36 pictures a second |
| 12-22, before the frame queue | 257 |
| 12-22, with it (`22f41cd44f9`) | 125 to 164, by the reserve it may use |
| 12-23, a match opens at 60 too (`65dd56a6cc4`) | 10 of 15,346 |
| 12-24, release | 8 of 15,344: the first picture of each match, under its opening |

The heaviest match known (Ike, Palutena, Fox and Mario on Sector Z, items at the highest
rate) has 1 of 3,422. On the owner's DS, from a flashcart, the game's own count reads 59.9
and no late picture; its memory figures were the emulator's to within 0.1.

## What brought it

- **The frame queue** (`fff98935d99`). A single heavy picture no longer drops the match to
  30: finished pictures wait, and light neighbours pay for it. Price, by simulation: 5 ms
  more from the button to the picture with two fighters, 10 with four.
- **Less work in the logic tick** (`c8a10537baa`, `45e5f131893`, `ce628a989d6`,
  `6ec1b5ab095`): poses, floors, hits and whatever stands still. Changes of a fighter's
  status were the dearest ticks: a clip's prepared start was never taken at frame 0, and a
  clip that begins in its middle replayed up to 835 keys.
- **Less work in drawing** (`d4ddf158c68`, `a326d4daf55`, `dec545acad2`, `215c1e4917a`): the
  stage as one list, a fighter's list kept and only posed anew, the joints' kernel by hand
  in assembly (24.1K ticks a picture to 17.5K).
- **First sights belong to the load** (`c2a621d4e8e`, `9267a65dfce`): textures, lists and
  clips that a match shows for the first time are made before it.
- **The compiler and the fast memories** (`8ef532d6077`): a profile of real matches (-25.7K
  a picture), functions on cache lines of their own (-9K), ITCM and DTCM chosen by
  simulating the caches (-17K).
- **Memory** (`f1917eeff2f` and others): code that only menus run leaves a battle, 60 KB.
  Free heap is the clips' cache, so every KB saves card reads.

## What did not help

Thumb code for the renderer (+5 to +15K), other orders or tighter packing of functions,
`-Os`, `-falign-functions` (the ROM hangs at boot), more code in shared WRAM (-1K in the
middle, +8.6K at P95). Of a busy picture's time 27 % is running, 39 % filling the code cache
and 23 % the data cache, and nearly every line of code is fetched once: only less work
helps, not another place for it.

## Rules that came out of it

- **A gate ROM shows only the first match, without menus.** Faults of the menu path and of
  the second match are not in it: a texture matrix left by the character select, a clip's
  leftover from the last match, a shadow uploaded from the stack. New things to see are
  looked at enlarged, on a light floor, in a match reached through the menus, and again in
  the third match.
- **The 3D engine's swap** never goes out while VCOUNT is 192 to 262, and **textures** go in
  only behind the retrace: black lines on a real DS, invisible in every emulator.
- **DMA does not see DTCM**, where two of our stacks lie
  ([STABILITY_AUDIT.md](../STABILITY_AUDIT.md)).
- **Translucent over translucent** needs different polygon numbers, or the upper one is not
  drawn.
- **An image is as large as its mask, not as its tile's window**: a mirrored quarter read as
  a whole one showed PK Thunder and Thunder Jolt as stripes for three months.
- **A shortcut has to be seen taken**, not only seen to change nothing: count its calls.
- **A check has to find the fault when it is put back in.** One check moved the very count
  it relied on and passed 1,567 times beside a hang.
- **In a wireless match nothing in a tick may go by time, by drawing, by an address or by
  the card**: other consoles have others of them.

## How to measure

`scripts/tools/bench.py` plays rosters on a gate ROM (`build_gate_rom.ps1`), pairs every
picture with a baseline's and compares the state of each tick; `--shots` compares pictures.
At locked pacing (`gNdsBattlePace=2`) it measures cost, at automatic pacing (`0`) what a
player sees. `scripts/tools/calltree.py` says where a picture's time goes.
