# Known issues

What is missing, different from the N64 or untested, as of December 25, 2026. Bugs reported from playtesting are in
[BUGS.md](BUGS.md). The ledger that stood here from July to October 2026 is
[archive/KNOWN_ISSUES_2026-07_to_10.md](archive/KNOWN_ISSUES_2026-07_to_10.md); nearly all of it is settled.

## Missing

- The opening movie. The game starts at the title screen.
- The demo that the title screen plays when it is left alone, and **How to Play**. Whoever brings How to Play up: its
  script waits for the stick's material to read exactly frame 15 (`scexplain.c:324`). At two ticks a picture the
  material counts 0, 2 ... 14, 16 and misses it. Play the stick and its spark at the source's rate, as
  `battleship_efmanager.c` does for the small electric spark.
- The Characters screen under Data. Its row is there and does not open.
- **Pictures that stand still.** Planet Zebes' acid, the reflections of Meta Crystal, ten pictures on Dinosaur Land, and
  those of four added boards (Board the Platforms of Sonic, Wolf and King Dedede, Break the Targets of Crash).
- **Textures that are not ready.** Two to four times in an hour of random play a battle began without the texture of the
  dust behind a fighter who is hit away, and of Fox's gun (`gNdsDamageFlyMDustTexturePrepareFailCount`,
  `gNdsRendererFoxGunFailCount`). What one sees of it has not been looked at.
- **Bones of Mr. Game & Watch and Meta Knight.** Every other fighter shows his when electricity hits him. Where these two
  come from, the first has none and the second has kept Jigglypuff's, a pink ball; here both show their body.

## Different from the N64, on purpose

In December 2026 every function that the port wrote by hand under one of the N64's names was held against the source:
1,438 of them, 610 word for word the same. The 413 that are really written anew were compared one by one, most of them
by running both on the same inputs. What was wrong is mended. What still differs, knowingly:

| What | How much |
| --- | --- |
| Floors, ceilings and walls are tested in fixed point (`mpCollisionCheck...LineCollision...`) | 1.25 million sweeps with a match's own inputs on 19 stages: 4 hit or miss otherwise, 1.2 % of the hits lie more than 0.01 units apart |
| The turn of a fighter on a slope is worked out another way (`mpCommonUpdateFighterSlopeContour`) | Held against the source by `scripts/fighters/test_slope_contour.py` |
| The bounds of a moving stage are not cut to whole units (`mpCollisionUpdateBoundsCurrent`) | Less than one unit. Read by CPU players, the crowd and the bosses |
| The sparks of a fireball on the ground are three pictures, not a particle generator (`efManagerFireGrindMakeEffect`) | Looks alike; no caller uses what it returns |
| The camera counts in whole numbers | 1.0 to 1.3 units off at the eye on average, 13 at most, over 6,000 ticks; it does not grow |
| Below 60 pictures a second a picture stands for two ticks | What the source counts by pictures is counted by ticks, or it would end too soon or too late |
| The DS mixes 16 channels and cuts the sum | A sound that starts among many loud and young ones starts lower (`kNdsAudioFgmCrowdGain`) |
| The DS has no second combiner cycle | Item flashes are a second, translucent pass: within 3 of 255 of the source's mix |

Fighter and stage balance is changed on purpose, too: [balance/](balance/README.md). One effect of it is known and left:
with its larger box a fireball that starts 50 to 75 units above a floor falls through it. Mario's and Kirby's hands are
higher than that, so it takes a slope or a platform beside them; nobody has seen it in a match.

## What only real hardware can tell

- **A DSi.** The version of December 18 crashed on a player's DSi in Break the Targets, and we could not repeat it. The
  whole story: [STABILITY_AUDIT.md](STABILITY_AUDIT.md).
- **Wireless between real consoles.** It has been played for hours in the emulator, with 2, 3 and 4 consoles and with a
  tenth of the packets lost, but not on hardware.
- **What stops the 3D engine for good.** An unfinished polygon does, by the documentation, and a command cut short did
  on an original DS in October. An emulator forgives both. What the lists may hold is in
  [STABILITY_AUDIT.md](STABILITY_AUDIT.md) and in the rules of [P8/SIXTY_FPS.md](P8/SIXTY_FPS.md).

## Traps

- **An arena that is full does not return NULL, it stops the game.** `syMallocSet` keeps the source's endless loop. The
  port writes down which arena, how much was asked for and by whom, and shows the freeze report. Whoever can do without
  asks `ndsSyMallocWouldFit` first.
- **Ten of the static `gs...` macros in `include/PR/gbi.h` are `{ 0 }`.** A static `Gfx` table made of them has the
  right length and does nothing. No native draw reads such a table. Whoever wants one has to give the macros their words.
- **A name `ll...` from the source's file tables is a variable here, not an address.** On the N64 the linker gives it
  its offset as address. `file + (intptr_t)&llName` is a wild pointer here.
- **Read the finished program, not a header.** A default in a header may be overridden in the makefiles (the effects
  have 38 places, the header says 12), and a stub may win over a function that is there (`arm-none-eabi-nm`: `W`).

## What we draw against what the source draws

Since 2026-12-25 every effect, weapon and item of a copied match can be drawn by the source's own display code and by
ours, side by side. It named the hard pillar of PK Fire, Starmie's Swift, the missing flashes, PK Fire's invisible bolt
and the billboards of the wrong width by itself. It is a lab tool and not in the repository yet. It sees shapes, places
and colours of whole objects, no single texels. For those there is only a plan:

### Image by image (plan, 2026-12-24)

PK Thunder and Thunder Jolt showed stripes of the wrong images from 2026-09-20 until
`6fce3ac431c`. PK Fire's pillar of light was a hard rectangle until 2026-12-25, when a picture taken
for something else showed it. No check sees such a fault: the match's state is right, and a texture
is bound.

**The comparison**, by script, for every texture that a match shows:

1. Ours, from the emulator: texels, size, format, wrap and flip bits, palette, transparent colour,
   over the coordinates its polygons use.
2. The source's image, palette and tile (window, mask, shift, mirror, clamp), decoded by a small
   model of the N64's tile over the same coordinates.
3. Texel against texel in the DS's steps. Copied images must be equal; those made smaller, softer
   or with light in them have a limit for each kind. One line a texture (equal, close, or wrong in
   size, wrap, palette or transparency), sorted by the error times the area seen.

**There is** the texture dump of a patched melonDS (twelve matches and the 1P Game: 1,105
textures), a search in it for that one fault (six textures, all of these two moves), a list of the
31 kinds of tile in the generated owners that are larger than their image, and a decoder for the
N64's formats, without the tile (`scripts/p6/model_scene.py`). Patch and scripts are not in the
repository yet.

**Missing** are

- the source of each texture. The content alone found one for 405 of 903, some perhaps by chance.
  So the converters in the game have to log image, tile and palette in a lab build (ten places
  upload textures), and the generators that bake texels (about 17) to list file, offset and tile;
- the tile model and the comparison;
- what no match happens to show: a second session had 25 textures the first had not, and lacked 39.
  Packs can be compared without the game, for the rest a lab run has to make every effect once.

**Cost** (estimates): first the textures converted in the game, where the fault was: some 400 lines,
one lab build, an hour with one emulator. Then the generators' lists, a few lines in each, but every
pack is made again. The lab run last. The release ROM stays as it is.
