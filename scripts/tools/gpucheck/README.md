# gpucheck -- what the 3D engine is given

`melonds-gpucheck.patch` puts four checkers into melonDS. They look at what the program
hands to the 3D engine, not at the picture, and so find what the emulator draws without
complaint and a console may not. `scripts/tools/gpucheck.py` runs them and reads their
files. Each sleeps until its variable names a file; none changes what the emulator does,
so a match plays as it does without them (a little slower on the PC).

| check | finds | was good for |
|---|---|---|
| `words` | command words that break GBATEK's rules, with the function that wrote each | packed words that end without a parameter: 1,187 in the released stage lists, the fighters' shadows (`25e64e6c15f`) |
| `banks` | shown polygons whose texels or palette lie where no VRAM bank is texture memory: they read 0 | the winner's gleam in Results, from a bank that the background had back (`546b52a252f`) |
| `textures` | every different texture a shown polygon had, as the engine reads it: one read at the wrong size, or from a place that is another's by now, is a picture no asset has | PK Thunder's and Thunder Jolt's bursts, read at double width (`6fce3ac431c`) |
| `alpha` | the alpha test and its reference by scene: under one that a scene before left on, soft edges vanish | that the darkened Results have it and nothing else (`f35d05f7c22`) |

## Running it

A match of a gate ROM, in one of the PC's emulator places (`bench.py`):

```powershell
python scripts\tools\gpucheck.py run build-sweep-s16 mixE-g1 mixE:1
```

It plays `--frames` pictures (1500, about a minute), prints what each check found and keeps
the files as `builds/gpucheck/<TAG>.words`, `.words.sum`, `.banks`, `.textures`,
`.textures.txt` and `.alpha`. It exits with 1 after a fault of the words or a shown polygon
without a bank.
`--checks words,banks` runs only these; `--shots` keeps both screens before, with and
twice after the first shown polygons without a bank (`bench.py`'s raw format).

Menus, 1P and Training need a walk ROM, under any runner that takes another emulator and
hands on its environment:

```powershell
python scripts\tools\gpucheck.py env builds\walk-u16\smash64ds.elf builds\gpucheck\menus | Invoke-Expression
scripts\tools\probe_session.ps1 -Build walk-u16 -Tag menus -Seconds 600 -MelonPath D:\Stuff\DevFolder\Recomps_DS\melonDS-gpucheck\release\melonDS.exe
python scripts\tools\gpucheck.py words builds\gpucheck\menus\gpucheck.words.sum builds\walk-u16\smash64ds.elf
```

(`-MelonPath` needs a `melonDS.toml` and a `storage\` beside the exe, as `../gxtrap/README.md`
says. `gpucheck.py run` makes its own.)

## Reading `words`

A `fault` breaks a rule: a packed word without the 0 it needs behind it, a list that ends
inside a command, the processor writing while a transfer runs, an unfinished polygon at
BEGIN, END or SWAP, a stack too full or too empty. None may be left.

A `note` is allowed, and a place to look at first when a console shows what the emulator
does not: a list that leans on the colour, texture or corner that the transfer before it
left, a matrix restored that was not stored since the swap, commands inside a polygon or
behind the swap. It also tells of wasted words. The game has five kinds:
`BETWEEN_THE_CORNERS_OF_A_POLYGON` (matrices of skinned fighters, light vectors),
`BEGIN_WITHOUT_CORNERS`, `RELATIVE_CORNER_BEFORE_A_WHOLE_ONE`, `SWAP_WITHOUT_END` and
`BEHIND_SWAP_IN_THE_SAME_TRANSFER`. A session through the menus, twelve matches and the
whole 1P Game (2026-12-24, 755 million words) had these and no fault: another kind is new.

`FILE` holds each kind once, when it first happened, with the words around it: `>` marks the
word at which it was noticed, which can be the one behind the word at fault. The letter is
the sender (D a DMA, C the processor at the packed port, P at a command port), then what
the word is (c a command word, p a parameter, 0 the filler). `pc` and `lr` are the store
into main memory that made the word, and not the transfer. The ARM7 as the writer means a
file from the card. 0 means that nobody was seen: the store went past the data cache.

The last figure of the `.sum` is how full 112 words (a GXFIFO DMA block) can make the
queue; it has 256 places.

## Reading `textures`

```powershell
python scripts\tools\gpucheck.py textures builds\gpucheck\mixE-g1.textures sheet.png
python scripts\tools\gpucheck.py compare old.textures new.textures only-new.png
python scripts\tools\gpucheck.py halves builds\gpucheck\mixE-g1.textures
python scripts\tools\gpucheck.py tiles
```

- The sheet is to be looked at; clear texels are purple. `.textures.txt` says in which
  frames each one was shown.
- `compare` is the check of a change: the same match before and after it, and only what
  the change meant to touch may be new.
- `halves` lists textures with 16 rows whose two halves are alike but not equal, as when an
  image half as wide is read at double width. Some real images are like that: in a session
  of 1,105 textures it named all six misread ones, and five that are right.
- `tiles` needs no emulator: tiles of the generated effect programs that are larger than
  the image their masks hold. The N64 mirrors or repeats the image there. Code that uploads
  the tile's size and not the image's reads past it.

A dump holds the game's own art: it stays in `builds/`, never in git.

## An engine that stops

`melonds-gpustop.patch`, on top of the other one, lets the 3D engine stop at a chosen picture, as the owner's DS did in
October 2026 and no emulator does. Its queue goes on taking words, and a processor that writes to the full one stands
still. What the game has to do then is in `src/nds/nds_gx_engine.c`. To repeat the runs (a gate ROM's match; Results,
scene 24, of a walk ROM under any runner; its log):

```powershell
python scripts\tools\gpucheck.py run pg21 mixE-dead mixE:1 --stop dead,600
python scripts\tools\gpucheck.py env builds\walk-u16\smash64ds.elf builds\gpucheck\results --stop dead,100 --scene 24 | Invoke-Expression
python scripts\tools\gpucheck.py stopped builds\gpucheck\results\gpucheck.stop
```

`dead` and `empties` never come back, `clear`, `shifted`, `power` and `halves` do, each by another way (`GXStop.h` in the
patch). A good run has as many pictures a second behind the stop as before it, and never `HALTS THE PROCESSOR`: 29.9 and
28.9 for this match on `pg21`, 5.0 on `pg20`, which did not know of it yet. `run` also tells by scene how full the queue
would have been when the game noticed, in every picture and not only in that of the stop (250 is where the game's own
tries to wake the engine end).

## What they do not see

- What the chip does with a word: a clean list can still meet a fault of the hardware.
- An upload while the engine draws, for which the bank is gone for some lines: a console
  shows them black (`7550ff6e605`), the emulator draws a picture at one go, and `banks`
  looks once, right before it.
- Two consoles in one program (`../linkclock/`), a program run by the JIT (its stores have no
  writer) and the DSi's own DMA (its words count as the processor's).

## Making it

The patch is against melonDS-Accurate at commit `4a1abf61`, with or without
`../calltree/melonds-calltree.patch` and `../linkclock/melonds-linkclock.patch` below it.
`gpucheck.py run` needs the first of the two only for its debugger stub, which reads memory
as the program does. From PowerShell, with the MSYS2 `ucrt64` tools in the path:

```powershell
git clone <melonDS-Accurate> melonDS-gpucheck
cd melonDS-gpucheck
git checkout 4a1abf61
git apply <repo>\scripts\tools\calltree\melonds-calltree.patch
git apply <repo>\scripts\tools\gpucheck\melonds-gpucheck.patch
git apply <repo>\scripts\tools\gpucheck\melonds-gpustop.patch
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON -DUSE_QT6=OFF -DCMAKE_PREFIX_PATH=<ucrt64>/qt5-static
cmake --build build -j 8
```

Copy `build\melonDS.exe` to `D:\Stuff\DevFolder\Recomps_DS\melonDS-gpucheck\release\` when the
build has ended, or name it to `gpucheck.py run` with `--exe`.

`test_gpucheck.py` takes `GXCheck.h` out of the patch, compiles it with stand-ins for the
emulator (`player.cpp`) and gives it made-up commands, polygons and pictures: a case for
every rule, and the script reads what comes out. A new rule needs a case there.
