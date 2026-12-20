# How the port works

A guide for developers who want to understand this project, review it or help with it. It explains the design in plain
terms and points to the detailed documents. If you only want to build and play the game, read the
[main README](../README.md) instead.

## In one paragraph

This is the real Super Smash Bros. for the N64, compiled for the Nintendo DS. The game's logic is the decompiled N64
C code ([BattleShip](https://github.com/JRickey/BattleShip)), mostly unchanged. Around it sits a DS backend written
for this project: rendering, menus, audio, storage, input and wireless. The DS cannot run the N64 game the way the N64
does, so much of the work is done ahead of time on the PC (the build converts and precomputes graphics, animations
and music), and the DS mostly plays back prepared data. It runs at 30 frames per second with the game logic at the
original 60 updates per second.

It is not an emulator (nothing interprets N64 code or N64 graphics commands on the DS), and it is not a remake (the
game logic is the original code).

## Where things are

| Folder | What it holds |
| --- | --- |
| `decomp/` | Read-only reference sources: the BattleShip decompilation, the [ssb-decomp-re](https://github.com/VetriTheRetri/ssb-decomp-re) decompilation, the Super Mario 64 DS decompilation (used to learn how a DS game does things), and Smash Remix / Remix Plus Extra (git submodules). Never edited. |
| `src/import/` | The game's own C files compiled for the DS. Each `battleship_*.c` includes the original source file and adds only what the DS needs around it. |
| `src/port/` | The glue between the game and the DS: the game's task scheduler, loading and relocating the game's data files, the battle loop, diagnostics. |
| `src/nds/` | The DS backend: renderer, menus, HUD, audio, storage, input, saving, wireless (`net/`). |
| `src/nds/arm7/` | The program for the DS's second CPU. |
| `src/host/` | PC-side code, including the reference renderer the DS renderer is checked against. |
| `include/` | Headers: the game's own structures (kept layout-compatible) and the backend's APIs. |
| `scripts/` | The asset converters and the build tools (mostly Python), plus test drivers. |
| `Makefile`, `mk/`, `linker/` | The build: compile flags, generated data, the memory layout. |
| `docs/` | Documentation. See [docs/README.md](README.md) for a map. |

[DECOMP_MAP.md](DECOMP_MAP.md) explains the reference sources in more detail, and [ARCHITECTURE.md](ARCHITECTURE.md)
lists the rules the code follows.

## The two CPUs

The DS has two processors, and the port splits the work like this:

- **ARM9 (67 MHz):** everything you see. The game logic, the renderer, the menus and HUD, deciding which sounds and
  music play, and reading game data. Its time is the main limit of the whole port.
- **ARM7 (33 MHz):** support work. It runs the SD card driver of the flashcart (DLDI) and a storage thread that
  answers all of the ARM9's file reads, including reading the next animation data ahead of time during a match. It
  also streams the music, plays the sound samples and runs the wireless link.

Moving more work to the ARM7 was tried. Both CPUs share the same main RAM, so extra ARM7 work mostly caused memory
contention and stutter; it keeps the jobs above.

## Timing: 60 Hz logic, 30 FPS picture

The N64 game updates its logic 60 times a second. The port keeps that: each drawn frame runs two logic updates
(`NDS_UPDATES_PER_PRESENT` in `mk/config.mk`), so gameplay timing is the original, and the screen is redrawn 30 times
a second. The budget for one drawn frame is about 1.12 million ARM9 cycles, and the target in
[PROJECT_GOAL.md](../PROJECT_GOAL.md) is that 95% of frames in heavy matches stay under it. Busy moments, such as four
fighters with many items, can still slow down a little.

## Drawing the game

The N64 draws by sending display lists (graphics commands) to its graphics chip. The DS's 3D engine is very
different, so **no N64 graphics commands are interpreted on the DS**. Instead:

- **At build time,** the converters walk the game's display lists and turn them into native DS drawing programs: for
  each fighter, stage and effect, generated code and data that send commands straight to the DS 3D engine. Textures
  are converted to DS formats. (These are called "native owners" in the code and older docs.)
- **On the PC,** a reference renderer (`src/host/graphics_reference/`) draws what the N64 code describes. The DS
  renderer was built to match it, so a mismatch is a bug in the DS renderer, not a matter of taste.
- **2D** (menus, HUD, text, sprites) uses the DS's 2D engines. The menu screens are rebuilt for the DS (the "menu
  shell") while their behavior follows the original menus.
- **Two screens:** the game is on the top screen; the bottom screen shows match information.

The first version of the renderer was a software renderer: correct, but under 1 frame per second on the DS. A
hardware renderer was then written to give the same image, and it has been optimized since.

## Memory

| Memory | Size | What the port uses it for |
| --- | --- | --- |
| Main RAM | 4 MB | The program (about 2.9 MB including its data), then the heaps for the current screen. In the heaviest wireless matches the free heap went down to about 30 KB. |
| ITCM (fast code memory) | 32 KB | The hottest code: math routines, memory copies, parts of the renderer. Full: 32,728 of 32,768 bytes. |
| DTCM (fast data memory) | 16 KB | Hot data and stacks. 12 KB used. |
| Shared WRAM | 32 KB | Given to the ARM9. |
| VRAM | 656 KB | Textures, palettes and 2D graphics, assigned per screen. |
| ARM7's own WRAM | 64 KB | The ARM7 program. Nearly full. |

The menu code lives in an **overlay**: a region of memory that a battle reuses for its own data while the menus are
not running. Each screen loads what it needs into a memory arena that is cleared when the screen changes.

The current numbers and the work done on memory are in [P8/P8_STATUS.md](P8/P8_STATUS.md) and
[RAM_RECOVERY_PLAN.md](RAM_RECOVERY_PLAN.md).

## Precomputed versus computed

The N64 has a fast CPU for its time and computes a lot while the game runs. The DS's ARM9 cannot, so the build
precomputes as much as it can on the PC, and the DS plays back the result:

| What | On the N64 | In this port |
| --- | --- | --- |
| Fighter and stage graphics | Display lists interpreted by the graphics chip | Native DS drawing programs generated by the build |
| Textures | N64 formats | Converted to DS formats, some into atlases |
| Fighter animation | Computed from compact animation data | Dense animation tracks prepared by the build and streamed from the SD card during matches |
| Music | Synthesized from sequences and instruments while playing | Rendered to audio streams by the build, streamed by the ARM7 |
| Sound effects | Synthesized | Prepared as a sample pack |
| Particles and effects | Computed | Partly prepared as banks |
| 1P Game intro pictures | Drawn live | Drawn once by melonDS during the build and stored as pictures |

The cost of this approach is size: prepared data is larger than what it replaces, so it does not all fit in RAM.
During a match the port keeps reading data from the SD card (through the flashcart's FAT filesystem, a few MB per
second depending on the card), and the ARM7 reads animation data ahead so the ARM9 rarely waits. Now and then, a slow
read still pushes a frame over budget.

**This is the main design limit of the port.** It carries the N64 game's structure over to the DS and makes up the
difference by precomputing, which trades CPU time for memory and card reads. It reaches a stable 30 FPS. A 60 FPS
version would most likely need a different design that is built around the DS's hardware (for example an animation
and asset system designed for the DS from the start), not more low-level optimization of this one.

## Math: floating point and fixed point

The N64 code uses floating point. The ARM9 has no floating-point hardware, so every float operation runs in software.
The port speeds this up two ways:

- **Fast float routines** written for the ARM9 and placed in ITCM (`src/nds/nds_float_*`).
- **Fixed point** (integer math) in the hottest paths: collision, the animation curves, fighter poses and the
  renderer's transforms. Roughly 90% of the hot math is fixed point.

Converting everything to fixed point, and compiling with "fast math" options, were both tried: each made the game
faster but broke gameplay with small math errors. The remaining float code is a known area where speed could still be
found, carefully.

## Wireless play

Wireless matches use **lockstep**: every DS runs the whole simulation, and only the players' button presses are sent
over the air, with an input delay of two drawn frames (about 67 ms). This only works if every console runs exactly the same program and data,
so the build checks that the ROM is byte-identical to the reference, and the lobby compares a build id before letting
anyone join. The design is in [P3_Multiplayer/](P3_Multiplayer/P3_STATUS.md).

## How it is tested

- **An accurate emulator.** Stock melonDS does not model the ARM9's caches and runs this game faster than a real DS.
  The project uses its own melonDS build that models them (and is set slightly slower than real hardware), so
  performance measurements are close to a real console.
- **Scripted runs.** Test builds can walk the menus by themselves and play matches with CPU players. Scripts drive them
  through melonDS's GDB connection and read counters out of the game's memory (frame cost, heap use, failures).
- **A stability matrix.** Every mode with every fighter, 30-minute four-player matches with every item, wireless
  sessions with two, three and four consoles, and stress tests with less memory and slow storage. The results are in
  [STABILITY_AUDIT.md](STABILITY_AUDIT.md).
- **Reproducible builds.** Two different PCs build byte-identical ROMs, and every release build is checked against
  those reference hashes.

The commands are in [VERIFYING.md](VERIFYING.md).

## The build

`build.cmd` runs one PowerShell script that installs a pinned toolchain, extracts the game's files from your ROM,
applies Smash Remix and Remix Plus Extra to it, converts everything for the DS, renders the 1P Game's intro pictures in
melonDS, compiles the ROM and checks its hash. The steps, the tools and what each one checks are described in
[RELEASE/RELEASE_STATUS.md](RELEASE/RELEASE_STATUS.md).

## Where help would make the biggest difference

- **Frame rate.** A stable 60 FPS needs a new design around the DS (see "Precomputed versus computed"). Ideas and
  experience from people who know the DS well are very welcome.
- **The remaining floating-point code**, converted without changing gameplay.
- **Card reads during matches,** which cause the occasional slow frame.
- **Open bugs and missing pieces:** [BUGS.md](BUGS.md), [KNOWN_ISSUES.md](KNOWN_ISSUES.md), and the list in the main
  README.

## How this project was made

The project is led and playtested by one hobbyist developer (rockenrooster). Most of the code, tools and
documentation were written by AI coding agents (Anthropic's Claude) working under his direction. The many planning and
status documents in [archive/](archive/README.md) are those agents' working notes: plans, measurements and reviews kept
as history. They are detailed and accurate for their time, but written for the agents, not for readers; this guide and
the documents linked from [docs/README.md](README.md) are the place to start.
