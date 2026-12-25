# How the port works

A guide for developers who want to understand this project, review it or help with it. It explains the design in plain
terms and points to the detailed documents. To set up and make a change, read [DEVELOPING.md](DEVELOPING.md). To
just build and play the game, read the [main README](../README.md).

## In one paragraph

This is the original Super Smash Bros. for the N64, compiled for the Nintendo DS. The game's logic is the decompiled
N64 C code (the [ssb-decomp-re](https://github.com/VetriTheRetri/ssb-decomp-re) decompilation, as pinned by the
[BattleShip](https://github.com/JRickey/BattleShip) PC port). Around it sits a DS backend written for this project:
rendering, menus, audio, storage, saving and wireless. The DS cannot run the game the way the N64 does, so much of the
work is done ahead of time on the PC: the build converts and precomputes graphics, animations and music, and the DS
mostly plays back prepared data. The logic runs at the original 60 updates per second; the picture runs at 60 frames per
second when a match is light enough and at 30 when it is not. On top of the original game, it has fighters and stages from the Smash Remix mods and, in Version B, Ike and
Palutena.

It is not an emulator (nothing on the DS interprets N64 machine code or N64 graphics commands), and it is not a remake
(the game logic is the original code).

## Where things are

| Folder | What it holds |
| --- | --- |
| `decomp/` | Reference sources, treated as read-only. `BattleShip-main/` holds the decompilation the game code comes from (`BattleShip-main/decomp/`). `sm64/`, `sm64-nds/` and `sm64ds-decomp/` are the Super Mario 64 decompilation, a port of it to the DS, and a decompilation of Super Mario 64 DS, used as examples of DS techniques. `smashremix/` and `smashremix-plus-extra/` are git submodules. |
| `src/import/` | The game's own C files compiled for the DS. Most `battleship_*.c` files include an original source file whole and add only what the DS needs around it; a few replace hot functions with DS versions (for example the `*_fixed.c` files). |
| `src/port/` | The layer between the game and the DS: the game's task scheduler, loading and relocating the game's data files, collision, the renderer adapters, and the Smash Remix fighters' code (`nds_p4_*.c`). |
| `src/nds/` | The DS backend: renderer, menus, HUD, audio, storage, saving and wireless (`net/`). |
| `src/nds/arm7/` | The program for the DS's second CPU. |
| `src/host/` | PC-only code: retired software renderers kept as references for host tests. |
| `include/` | Headers: the game's own structures and the backend's interfaces. |
| `scripts/` | The asset converters and generators (mostly Python), the build and the test tools. |
| `Makefile`, `mk/`, `linker/` | The build rules, the build options and the memory layout. |
| `docs/` | Documentation. [docs/README.md](README.md) is a map. |

[DECOMP_MAP.md](DECOMP_MAP.md) explains which reference source to read for what, and [ARCHITECTURE.md](ARCHITECTURE.md)
lists the rules the code follows.

## The two CPUs

The DS has two processors, and the port splits the work like this:

- **ARM9 (67 MHz):** everything you see. The game logic, the renderer, the menus and HUD, choosing which sounds and
  music play, and asking for game data. Its time is the main limit of the whole port.
- **ARM7 (33 MHz):** support work, in `src/nds/arm7/`. It runs the flashcart's SD card driver (DLDI) and a storage
  thread that serves all of the ARM9's file reads, including reading animation data ahead during a match. It streams
  the music, hosts the system services the ARM9 uses for sound, and runs the wireless link.

Moving game work to the ARM7 was decided against (August 2026): it is a much slower CPU with different memory
characteristics, it already carries the system, audio and storage duties, and synchronizing the two CPUs would add a
new class of timing bugs. The project aims instead to make work disappear, by precomputing it or by using the DS's
hardware (the 3D engine and DMA).

## Timing: 60 Hz logic, a 60 or 30 FPS picture

The N64 game updates its logic 60 times a second. The port keeps that, so gameplay timing is the original. What changes
is how many of those updates are drawn: a frame carries one update and is shown for one screen refresh (60 FPS), or
carries two and is shown for two (30 FPS).

The choice is made for every frame, after its first update, from the time left before the next refresh and the cost of
the last few draws (`ndsHostBattleFitFrame` in `src/port/taskman_seam_battle_host.c`). A match too heavy for one update a
frame stays at two until a run of frames shows room again, so it does not flip back and forth. In a wireless match every
console chooses for itself. `NDS_BATTLE_PACE` in `mk/config.mk` forces either for testing.

**Finished frames wait in a queue.** Most four-player frames take about three quarters of a refresh, and now and then
one takes much more: a fighter changes shape, a hit starts three effects at once. Drawn straight into the 3D engine,
such a frame is late, and the picture drops to 30 for a moment. So a battle frame is recorded instead: its 3D commands go
into memory (`src/nds/nds_gx_stream.c`), and lists that already lie there are only named. When the frame before it
appears, a chain of DMA transfers sends the recording to the engine by itself, while the CPU works on the next one
(`src/nds/nds_platform.c`, "THE FRAME QUEUE"). One frame is on the screen, one waits, a third is being made, and a slow
frame uses up the lead its neighbours built. The price is a longer way from a button to the picture. To keep it small,
the game does not run as far ahead as it could: it reads the buttons only a set reserve before the frame has to be
ready.

The last command of a frame, the swap, is no part of that chain. It follows by itself once the screen is being drawn.
Sent in the gap in which the console had just made the last one, it was the likely cause of black lines that a real DS
showed in a match's first seconds, and that no emulator shows.

**The 3D engine of a real console can stop.** The owner's DS did it twice in October 2026, in a match: it took no more
commands, and nothing but a restart helps then if a polygon was left unfinished. The game waits for it a sixth of a
second and tries what may bring it back. If nothing does, it switches the engine's geometry half off and goes on under a
picture that stands still, with sound, damage and a wireless partner, and each new scene tries again. The lower screen
says `3D CHIP STOPPED` and what a photo has to tell (`src/nds/nds_gx_engine.c`).

The recording takes 32 KB of the heap. A match whose fighters leave no room for that draws its entrances the old way and
starts to queue once GO! has gone from the screen: the sprite tiles of its letters, and those of TIME UP and GAME SET
until they are needed, then hold the recording. Since the code that only menus use left the memory a battle needs
(2026-12-23), every match measured had the room from its first frame, Ike and Palutena in one match included.

Costs are counted in ticks of the DS's 33.5 MHz timer, two ARM9 cycles each. A 60 FPS frame has 0.56 million, a 30 FPS
frame 1.12 million. On the accurate emulator, eight matches of four CPU players show 15,344 frames from their first
picture on, and 8 of them stand longer than a refresh: the first of each match, under its opening. A match of large
fighters on Sector Z with as many items as there can be has 1 of 3,422 (2026-12-24; three evenings before, four players
on Dream Land made 36 FPS). On the owner's DS, from a flashcart, the game's own count reads 59.9 FPS and no late frame.
What brought the most, what did not help and the rules that came out of it: [P8/SIXTY_FPS.md](P8/SIXTY_FPS.md).

The goal in [PROJECT_GOAL.md](../PROJECT_GOAL.md) is that, in representative play, 95% of frames fit in 1.12 million, and
that a stress match (four CPU players with the most demanding fighters on the heaviest stage, every item on) still feels
like a stable 30 FPS. With two updates in every frame, the 95th-percentile frame of that match on Sector Z takes
0.72 million now.

## Drawing the game

The N64 draws by sending display lists (lists of graphics commands) to its graphics coprocessor. The DS's 3D engine
works very differently, so **no N64 graphics commands are interpreted on the DS**:

- **At build time,** generators walk the game's display lists and turn each fighter, stage and effect into a native DS
  drawing program: generated code and data that send commands straight to the DS 3D engine (these are called "native
  owners" in the code). Textures are converted to DS formats.
- **What comes back is kept.** A fighter's list is made once, with every face, costume shade and part he can show, and
  after that a frame changes his matrices only. An item's or a weapon's list that is drawn a second time unchanged is
  kept as finished commands and sent under new matrices (`include/nds/nds_list_record.h`).
- **Every link is checked:** `scripts/check_native_only_rom.py` refuses a ROM that contains display-list scanning or
  other reference graphics code. Earlier versions did interpret display lists on the DS and drew some things in
  software; those paths were too slow and were removed. The retired software renderers are kept, PC-only, in
  `src/host/graphics_reference/` as references for host tests.
- **Order and depth:** the N64 game paints most of its picture in layers, and what is drawn later covers what was there.
  The DS keeps a depth for every pixel instead and draws everything solid first. So whatever the game paints over the
  fighters (flashes, flames, dust) gets a depth in front of them, and a fighter's shadow
  (`src/port/reloc_backend_fighter_shadow.c`) lies two pixel rows above its floor: the DS moves a polygon's corners to
  whole pixels, and at less than that half of the shadow would sink into the floor.
- **2D** (menus, HUD, text, sprites) uses the DS's 2D engines. The menu screens are native DS screens. Their behavior
  (cursor order, which button does what, which sound plays, which screen comes next) is transcribed from the original
  menu code, and their look is a close approximation of the N64 menus.
- **The 3D previews of the two selects** are finished on the PC: a stage as one command list with its textures
  (`nds_stage_preview.c`), a fighter as every list, texture and costume he can show there, in one piece of an archive
  (`nds_fighter_preview.c`). The ARM7 reads those nearest to the cursor ahead while the screen runs on, so a preview
  stands there a frame after the cursor stops. The fighter himself is the game's own object, run by its own scripts.
- **Two screens:** the game is on the top screen; the battle HUD is on the bottom screen. Behind it stands the stage's
  own background, and in the menus one of the game's menu backgrounds (`src/nds/nds_lower_screen.c`). The build makes
  these pictures (`scripts/menus/generate_lower_screen.py`): dark where something is written, and it stops if the text
  could not be read on one. The 2D engine draws them, so a match does not get slower by them.

## Memory

| Memory | Size | What the port uses it for |
| --- | --- | --- |
| Main RAM | 4 MB | The program: about 2.9 MB including its data. The rest is the heaps for the current screen. In the heaviest wireless test matches the free heap went down to about 30 KB. |
| ITCM (fast code memory) | 32 KB | The hottest code: the float and memory-copy routines, parts of the renderer and collision, and hot game functions, chosen by replaying recorded matches through the instruction cache's rules (`scripts/tools/fastmem_select.py`). 32,216 of 32,768 bytes used. |
| DTCM (fast data memory) | 16 KB | The main stack and hot data. 12,176 bytes used. |
| Shared WRAM | 32 KB | All of it given to the ARM9, for the battle fighters' structures, their pose data and their objects. |
| VRAM | 656 KB | Textures, palettes and 2D graphics, assigned per screen. New textures go in between two pictures only: lines the 3D engine draws meanwhile would be black on a real DS, though not in an emulator. |
| ARM7's own WRAM | 64 KB | The ARM7 program. Full; parts of the ARM7's work run from main RAM. |

The menus' code and data live in an **overlay**: a region of memory a battle borrows for its own data while no menu
runs, loaded again when a menu needs it. A script finds what else in the program only menus reach and moves it there
(`scripts/tools/menu_only.py`); every build checks that a battle never calls into it. Each screen also gets a memory
arena that is cleared when the next screen starts. What a battle leaves free holds fighter motions, so that fewer are
read from the card.

The current numbers are in [P8/P8_STATUS.md](P8/P8_STATUS.md), and how RAM is budgeted is in
[RAM_RECOVERY_PLAN.md](RAM_RECOVERY_PLAN.md).

## Precomputed versus computed

The N64 has a CPU with floating-point hardware and a separate coprocessor for graphics and audio, and the game computes
a lot while it runs. The DS's ARM9 has neither, so the build precomputes what it can on the PC, and the DS plays back
the result:

| What | On the N64 | In this port |
| --- | --- | --- |
| Fighter and stage graphics | Display lists, run by the graphics coprocessor | Native DS drawing programs generated by the build |
| Textures | N64 formats | Converted to DS formats, some packed into atlases |
| Fighter animation | Computed from compact keyframe data | Dense animation tracks prepared by the build, read from the SD card during matches; each begins with a picture of its first pose, so that a new action starts without parsing |
| Music | Sequences played through instruments while the game runs | Rendered by the build to compressed audio streams, which the ARM7 streams |
| Sound effects | Played through the audio library's sound banks | Rendered by the build into a pack of samples |
| Particles | Computed from particle scripts | Partly prepared as banks by the build |
| 1P Game intro pictures | Drawn live | Drawn once by melonDS during the build and stored as pictures (408 in Version A, 432 in B) |

The cost is size. The prepared data is much bigger than what it replaces (the built game is about 117 MB, against the
N64 cartridge's 16 MB), so it cannot all be in RAM. During a match the port keeps reading from the SD card through the
flashcart's file system, and the ARM7 reads animation data ahead so that the ARM9 rarely waits. Rarely is not never: in
the final 96-match test set, late animation reads made 6 frames late ([STABILITY_AUDIT.md](STABILITY_AUDIT.md)).

A card can also refuse a read. The match then goes on without that motion or sound and asks for it again later, a scene
that loads waits for its file, and the lower screen says `CARD READ ERROR: CHECK CARD/ROM` (`src/nds/nds_card_errors.c`).
A damaged card or ROM can also give wrong bytes without a word. So the build writes the sum of their words
(`scripts/nds_word_sum.py`) into the files of the N64 game and into the packs of fighters and stages made from them, and
the game adds the words up again as it turns them to its byte order. A file that is not right is read once more. If it is
wrong again, the load stops under that same line, and does not run into a crash later.

**This is the main design limit of the port.** It keeps the N64 game's structure and makes up the difference by
precomputing, which trades CPU time for memory and card reads.

What a read costs is mostly the asking: a card hands out whole sectors of 512 bytes, and each read has to begin anew,
however little is wanted. So small reads are served from a row of sectors kept in memory
(`src/nds/nds_audio_storage.c`), and a file is found through a table of names that the build adds to the ROM
(`scripts/nds_nitrofs_names.py`), with one read where the DS's own file system takes three to seven. A four-player match
that asked the card 3,389 times while it loaded asks 460 times now, and loads in 1.4 seconds on the emulator, not 2.3.

What a match will ask for is also known before it asks. The build puts lists of it into the ROM: one for every match, one
for each stage and one for each fighter, recorded from 36 matches (`scripts/loads/load_lists.txt`). While the ARM9 works on
one file, the ARM7 already reads the next ones into memory that the match does not need yet (`src/nds/nds_load_ahead.c`).
A list can be out of date without harm: what is not there is read as ever. The heaviest match loads in 1.1 seconds on the
emulator with it, and in 1.7 from an emulated slow card (2.7 before).

The second means is **not to do what nobody sees**. The N64 poses a fighter's whole body at every change of his action,
even if the next change comes in the same update; here the pose waits until something looks at a joint
(`include/nds/nds_ft_pose.h`). A blow farther from a fighter's hip than his bones are long is ruled out
without placing his arms and legs. A fighter's feet follow a sloped floor as on the N64 (`src/port/nds_ft_slope.c`), but on a level
one no joint of his is looked at for that. A sound is asked for in the update and started in the frame's idle time. Each of these must leave the game's state exactly as
the N64's order of work does, and the replay checks below compare that state in every frame.

The third is **where code and data lie**. A four-player frame runs some 120 KB of code through a cache of 8, and in heavy
frames half the time goes into fetching. What is fetched most lies in the CPU's fast memories (above), and the compiler
works from a record of what battles run (`scripts/tools/battle_profile.py`), so that branches nobody takes do not lie
in between. Every function of a battle also begins on a cache line of its own (`linker/nds_battle_lines.ld`).

## Math: floating point and fixed point

The N64 code uses floating point, which the ARM9 has no hardware for, so every float operation runs in software. The
port speeds this up two ways:

- **Faster float routines,** written for the ARM9 and placed in ITCM (`src/nds/nds_float_*`).
- **Fixed point** (integer math) in hot paths: collision, the animation curves and fighter poses, the renderer's
  transforms, the camera and parts of the CPU players' logic.

Fixed point is added one path at a time, where it measures faster and its results stay faithful to the original:
exact, or with small differences accepted on purpose (the battle camera's fixed-point version is one).
Converting whole subsystems at once was tried and was slower. Building with `-ffast-math` was also tried (October 2026): it changed
float results, so matches played out differently, and it gave no measurable speed gain. It is still available as a
build option (`NDS_FAST_MATH`) but is never used for releases.

## Wireless play

Wireless matches use **lockstep**: every DS runs the whole simulation, and only the players' button presses travel over
the air, one to four updates before they are played (the input delay: 17 ms, longer only while packets get lost). The consoles agree on the updates, not on the picture:
one may draw 60 frames a second while another draws 30. A console that has got ahead of the others lets one picture stand
a refresh longer, so that nobody spends the match waiting. This only works if every console runs exactly the same program
and data, so the build checks that the ROM is byte-identical to the reference, and the lobby compares a build id before
a console can join. The design is in [P3_Multiplayer/P3_STATUS.md](P3_Multiplayer/P3_STATUS.md).

## How it is tested

- **A timing-accurate emulator.** Measurements use the owner's melonDS build, which models the DS's timing more closely
  than stock melonDS (in the owner's words, "accurate to DS performance"). It reports about 40% more CPU time than stock
  melonDS for the same work ([PERF_LEDGER.md](PERF_LEDGER.md)).
- **Scripted runs.** Test builds can walk the menus and play matches with CPU players on their own. Scripts drive them
  through melonDS's GDB connection and read counters from the game's memory: frame cost, free heap, failures.
- **A stability matrix** before every release. In December 2026: the 1P Game, Training and the bonus stages with every
  fighter; 3- and 30-minute four-player matches with every item; 12 matches in a row through the menus; wireless
  sessions of 2, 3 and 4 consoles, also with every tenth packet lost and with consoles that had played different
  things before. 0 crashes, freezes or desyncs. October's also had 50 rematch laps, random matches, 16 KB less memory
  and slow SD cards ([STABILITY_AUDIT.md](STABILITY_AUDIT.md)).
- **Reproducible builds.** Two different PCs build byte-identical ROMs, and every build is checked against those
  reference hashes.

How to run them is in [DEVELOPING.md](DEVELOPING.md) and [VERIFYING.md](VERIFYING.md).

## The build

`build.cmd` starts one PowerShell script. It installs a pinned toolchain, extracts the game's files from your ROM,
applies Smash Remix and Remix Plus Extra, converts everything for the DS, draws the 1P Game's intro pictures in
melonDS, compiles the ROM and checks its hash. [RELEASE/RELEASE_STATUS.md](RELEASE/RELEASE_STATUS.md) describes each
step, the tools and what each check does.

## Where help would make the biggest difference

- **Measurements on real consoles.** On the owner's DS a match runs at 59.9 FPS. Other consoles (DS Lite, DSi, 3DS),
  other flashcarts and wireless matches between real consoles are not measured yet:
  `scripts/tools/build_benchmark_rom.ps1` builds a ROM that plays one match by itself and shows its numbers. Ideas and
  experience from people who know the DS well are very welcome.
- **The remaining floating-point code,** converted without changing gameplay.
- **Card reads during matches,** which cause the occasional late frame.
- **Open bugs and missing pieces:** [BUGS.md](BUGS.md), [KNOWN_ISSUES.md](KNOWN_ISSUES.md), and the list in the main
  README.

## How this project was made

The project is led, directed and playtested by its owner (rockenrooster). Most of the code, tools and documentation
were written by AI coding agents under the owner's direction, mostly Anthropic's Claude models; each commit's
`Co-Authored-By` line records which model wrote it. The many plans, boards and reports in [archive/](archive/README.md)
are the agents' working notes. They are detailed and accurate for their time, but written for the agents rather than
for readers. This guide and the documents in [docs/README.md](README.md) are the place to start.
