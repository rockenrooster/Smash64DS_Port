# Stability and reliability audit

## A 3D engine that stops (2026-12-25, code `858f7eb6ffa`)

The accurate emulator with a 3D engine that takes no more commands from a chosen moment on: for
good, until its queue is cleared (GXSTAT bit 29), until its geometry half or both halves have
been without power, or awake again with the numbers of a half-read matrix left over. The walk
ROM; how the game goes on is in `src/nds/nds_gx_engine.c`.

| Where it stops | Result |
| --- | --- |
| In a match on Peach's Castle, for good | 0.28 seconds lost, once, then 59.8 pictures and ticks a second to its end, through Results, the select, a second match and Sudden Death. Before: 5 pictures a second and dead in Results; the release of 12-18: 1.6 a second |
| There, until the queue is cleared or its power was off | back after 0.22 to 0.28 seconds; one that needs both halves off is back in Results, and the second match has the pictures of a healthy console, to the pixel |
| In Results at two moments, in both character selects, in the first pictures of a board and later, in the credits at their first command and later | the game goes on |
| On one of two linked consoles, the guest or the host | 0 desyncs, 0 aborts; the other one waits 17 and 18 refreshes, once (0 without a stop) |
| Places of 256 that its queue has taken when the program notices | 113 at most in versus, on the boards and in Training, 166 in the 1P Game with its ending and credits. Before: 1,416 in a match's load and 762 in Results, where the 257th halts the console |
| `scripts/effects/test_gx_engine.py` | 19 tests against a model of such engines; without any one of 16 protections they fail |

Not known: whether the ports of a real console take no writes while its geometry half has no
power (GBATEK, POWCNT1). An engine that stays stopped is made harmless that way.

## The release at 60 pictures a second (2026-12-24, code `2108ae1257f`)

The ROMs: gate `pg7`, walk `walk-1222`, wireless `net3`, play `play-1222a`, all of one state;
an accurate emulator, three at a time. The release is this code with a switch for the lower
screen's figures (SELECT on the title screen, `ba956533429`) and two mends (`8e670ebf4df`),
which have a row of their own: ROMs `pg9` and `net9`. In every run below: no crash, no freeze
report, no native failure, no read that the card refused.

| Run | What | Result |
| --- | --- | --- |
| 1P Game | all 32 fighters (the twelve, Metal Mario, the 19 others), eight minutes each, through every stage to Master Hand | 32 runs, 445 battles, all to the fight with Master Hand; lowest free heap 80,500 |
| Training | all 32 fighters, the next one in the list as the CPU, on all sixteen VS stages | 32 runs, each back to its select; 181,416 |
| Break the Targets, Board the Platforms | all 32 fighters | 64 runs; 250,644 and 131,008 |
| VS through the menus | 6 and 12 matches of three minutes in a row | 18 matches; 312,524, and within 8 KB from the first to the last |
| Four players, every item at the highest rate | eight line-ups with all fighters but Metal Mario in them, eight stages, three minutes each | 84,976 pictures (`pg9`): 14 stood for two refreshes, besides the first of each match; 151,024 |
| Half an hour each | four CPUs, every item at the highest rate: Donkey Kong, Samus, Link and Kirby on Hyrule Castle; Ike, Palutena, Fox and Mario on Sector Z | 108,465 and 108,401 pictures: 41 and 139 stood for two refreshes, none longer; free heap steady, 175,920 and 99,308 at the lowest |
| Wireless | five-minute matches, the heaviest line-ups, every item at the highest rate: four on two consoles, two on three, two on four, three on two that lose every tenth packet (three consoles and lost packets on `net9`) | 0 desyncs, 0 aborts, 59.2 pictures a second at the slowest |
| One power-on | twelve VS matches on all nine N64 stages, the whole 1P Game between the fifth and the sixth, the credits twice, a challenger, Sudden Death, a pause exit | no crash, freeze report or stall; free texture memory, palettes and heap the same to the byte at the first, sixth and eleventh match with one line-up, libc within 128 bytes; 124 million packed words to the 3D engine, none that breaks its rule (code `b0f58d0e47f`) |
| The same match alone, behind others and through the menus | eight stages forwards and backwards, seven more forwards, up to five matches in a row from the character select, the first and the second match behind the 1P Game and behind Training | every state digest and picture as alone, but the first picture, which the opening darkens |
| Garbage in the memories | the whole battle heap, the packets' memory, the fighters' WRAM and four texture banks filled with 0xffffffff, 0x7f7f7f7f or 0x02345678 before the match: twelve matches on fifteen stages | the same states and pictures |
| Time of later matches | matches 2 to 4 in a row against the same alone | 0.1 % more ticks a picture at the most |
| Every VS stage, both screens | sixteen matches of four with items, three pictures each, looked at | every stage has its picture on both screens; eight added fighters had no emblem behind their damage (mended, `94af5c435d5`) |
| Version A | a walk ROM without Ike and Palutena (code `51a48a7b01b`): the four selects with all 30 previews and 540 random choices, five matches of four in a row, both boards, Training, the Data screens, the 1P Game to its end with Snake and Link, the unlock table | 239 scenes, no crash, no native failure; nothing asks for the two; seeds, places and damage as in Version B at the 16 moments compared; lowest heap 142,292 |
| Linked consoles | two consoles with different cards and pasts; one drawing 60 pictures a second and one 30; four Palutenas and Kirbys with her power, their ledges, second jumps and flames; Sudden Death with one heap left full | 61 matches and 36 sudden deaths, 156,506 ticks, 78,340 compares: 0 desyncs ([P3_STATUS.md](P3_Multiplayer/P3_STATUS.md)); on `net9` 20 battles more, also with a slow card and 3 % of the packets lost on one side: 0 desyncs, 0 aborts |
| The two mends (`8e670ebf4df`), the ROM before them against the one with them | Ness's side smash against a fireball, a laser and a green shell; Koffing's clouds beside a standing fighter; four matches without either; three linked matches and a sudden death with two Nesses swinging at shots and a Koffing every few seconds | before: every shot hit Ness, the bat's sound was never asked for, the clouds had size 0 in all of 899 ticks and hit 3 times; now: each shot turns in the first tick the bat meets it and belongs to Ness, the clouds grow from 50 to 275 as in the N64's data and hit 26 times; the four matches are the same in every tick; linked, also with one console at 30 pictures and one at 60: 7,955 ticks, 48 shots sent back, 30 Koffings, the clouds' words the same on both consoles in all 24,704 places, 0 desyncs |
| Host tests | `scripts/tools/run_host_tests.py` | 1,031 of 1,031 |

**What this found, all mended:** from the second match on a fighter could lose his entrance and
play foreign memory (`4b6be941650`); two linked consoles with different cards did not agree on
the size of the heap (`c04e8fc8c63`); a console that leaves out a picture or reads ahead in idle
time laid its later objects elsewhere, and the hit code's kept worlds went by that place
(`897a3c12919`, `58f1b3954b7`); Sudden Death's letters went by what each console had free
(`77fe4d908e3`); the names of the credits were missing the second time in a session
(`8a516cbe738`). And for the eye: PK Thunder's head and wave and Thunder Jolt's bursts read a
mirrored quarter as a whole image and showed stripes, in the released version too
(`6fce3ac431c`); the healing sparkles were blocks (`51a48a7b01b`); Training and the bonus boards
never got the finer particle sheets (`b18b2ea569e`); the lower screen was black on Hyrule Temple
(`5f53d5cc002`), and Wolf, Sonic, Peach, Ganondorf, Crash, Snake, Mr. Game & Watch and Mad Piano
had no emblem behind their damage, in the released version too (`94af5c435d5`). Last, by reading
what a linked match had logged: Ness's bat sent no shot back and Koffing's smog had no size, in
the released version too (`8e670ebf4df`).

**What was not run:** wireless between real consoles; any console but the owner's DS.

## Words of the geometry FIFO (2026-12-24)

GBATEK asks that the last command of a packed word has a parameter; END, PUSH_MTX and
LOAD_IDENTITY have none. No emulator reacts to such a word and no console test has shown
that it does harm: a rule to keep, not a proven fault. An emulator that decodes every word
the FIFO receives, by processor and by DMA, against GBATEK's table counted them
(`scripts/tools/gpucheck/`, its `words`):

| State | Scenes | Packed words | Without a last parameter |
| --- | --- | --- | --- |
| `259d85b926d` | the scenes of the next four rows once more, the credits to their end and the picture behind them; Training with two pairs of fighters, one of them added ones, and items made from its menu; VS Record, Option and VS Options | 66,049,234 | 0 (*) |
| `be30582040c` | character select with previews, stage select, VS and Results, twice | 22,009,026 | 0 |
| `be30582040c` | the 1P Game: all 14 stages with both bonus rounds, Master Hand, the ending, 4,100 pictures of the credits | 23,596,629 | 0 (*) |
| `efebbf8d5ef` | Break the Targets with Luigi, Kirby, Crash; Board the Platforms with Luigi, Crash | 1,770,632 | 0 |
| `efebbf8d5ef` | VS on Dream Land, 700 pictures, with pauses | 1,915,143 | 0 |
| dev `25e64e6c15f` (+ effects' polygon numbers) | two four-player matches, 1,500 pictures each, entrances, magnifying glass, items at the highest rate | 6,428,821 | 0 |
| dev `3837c92da25` | menus, stage select, VS, Results, twice; Break the Targets with Luigi, Kirby, Crash; Board the Platforms with Luigi, Crash; VS on Dream Land with pauses | 26,430,577 | 31,481, all END of the fighters' shadows (new on 12-24, mended in `25e64e6c15f`) |
| released `344a07131f0` | Break the Targets with Mario and Kirby, 650 pictures; VS on Peach's Castle, Sector Z, Dream Land, 1,792 pictures | | 13 and 17 a picture on the boards, 12, 21 and 40 in VS |

(*) 16,989 packed words of the 1P Game end without a parameter and have the 0 behind them
that such a word asks for; the packer of the fighters' lists writes them so
(`scripts/fighters/fighter_list_emitter.py`). By the reference that is the same case as an
END of its own with its 0. The first five rows count from power-on, menus included; with
their parameters that is 407 million words in the first and 303 million in the other four.

The released version has 1,187 of them in its stage lists (775 PUSH_MTX, 412 END, in 67
stage programs: `scripts/stages/compile_nds_stage_gx.py`, lines 246 to 256 there). They go
out in every VS match measured as often as on the boards, so they do not set Break the
Targets apart: a broken rule that dev has mended, not an explanation of the crashes a
player reported from there. In all these runs there was no undefined command, no list that
ends inside a command, no processor write into a running transfer and no matrix stack
over- or underflow. (On the released Dream Land the stage's lists also set the matrix mode
between the corners of a triangle, about 40 times a picture; dev does so nowhere.)

## Crashes reported from a DSi (released `344a07131f0`, closed 2026-12-24)

Reported: Break the Targets crashes with some fighters, the same ones each time; some VS
matches run at 1 to 3 pictures a second; wrong textures in the match after such a one. We
have no DSi. What follows comes from the released code, built to the released ROM's hash,
in an emulator. The three do not have one cause that we know of.

Proven:

- **Slow matches.** One unreadable sector in the picture behind a stage is enough: the game
  asks for the picture again at every frame, three tries each, 1.4 pictures a second for the
  whole match (`nds_native_wallpaper.c` 365 and 648, `nds_audio_storage.c` 251). Unreadable
  motions: 8 a second (`reloc_backend_motion_cache.c` 2385, 2546). Now 59 and 44 of 60
  (`e2e3ffd103a`, `b5fbe7f1931`), and the lower screen says that the card fails.
- **A crash in a load.** A map that cannot be read, or is wrong, is a data abort
  (`reloc_backend_shims_map_collision.c` 332), and its report stood on a black lower screen.
  Now the load waits for the card, and the report can be read (`6fe65c9cdba`).
- **Texture registers written while a list is on its way to the 3D engine**
  (`177c725c3e4`). If the chip takes such a word as the list's own and stops at an unfinished
  shape, 53 pictures a second become 13 to 15, then the game freezes. A fault, but not the
  report, where the match went on and others followed it.

Excluded, as far as an emulator can:

- For the boards: unfinished shapes, a second DMA beside a list, a full queue, too little
  memory (119 KB free at least), the main stack, a slow card, memory full of another
  program's data, a slow 3D engine. Packed words without a parameter (above) do not set the
  boards apart: VS sends more of them.
- For VS: memory lost over nine battles, the heaviest fighters, a very slow card (24 pictures
  a second at least).
- Refused reads as the reason of a crash with the board in view: from its first picture on
  Kirby's reads only music and sounds. A bad stretch with the guard poses would stop just
  the fighters named, but in the load, before anything is seen.

Open:

- **Why Break the Targets crashes.** Four boards of the released version, the reported ones
  among them, ran to 11 seconds behind GO every time, with nobody at the buttons.
- Whether the card, or the copy on it, is bad. It would explain the slow matches; it is an
  inference.
- The wrong textures of the match after: not reproduced.
- What a real chip does with the boards' lists. A test ROM without game data sends them
  (`3d-chip-test-3`); no console has run it for us yet.

It would be decided by the SHA-256 of the file on the card or a try with another card, a
photo of both screens at the crash, and the list of the fighters whose boards fail. All
mends named here are in dev; they are no promise for Break the Targets.

## What DMA does not see (2026-12-24)

DMA reads main memory and video memory, never the ARM9's own data memory (DTCM, 16 KB at
0x02ff0000): it takes what main memory has at that address. Two of the stacks our code runs
on lie there, the main thread's and the hot stack of `src/port/coroutine.c`, which most of
the drawing uses. libnds uploads texels by DMA0, after it has written the cache back, so an
image made in a local array is right on one stack and noise on another.

- Seen on the owner's DS: the fighters stood on black specks instead of shadows. Only in
  matches started from the menus: while the scene's cover is on, an upload goes to libnds
  at once; under a picture it waits in a ring that the processor fills
  (`ndsPlatformGlUnderPicture`). The gate ROMs boot into the match and never showed it.
- `__wrap_glTexImage2D` now copies texels from that memory by the processor. All the same,
  the source of a copy is never a local array: `scripts/3d_vfx/test_dma_sources.py` looks
  through every copy and texture upload (two more were found, on stacks in main memory).
- So: whatever is new to see is looked at in a match that was reached through the menus,
  enlarged, on a light floor.

## P8 final matrix (2026-10-26, code `5e2b10ef04c`)

The P8 goal's stability matrix on the final tree, ship layout. ROMs: walk
`walk-p8u`, ship `play-p8x`, gate `gate-p8u`, soak `soak5-p8u` / `soak30-p8u`
(the gate target with 5- and 30-minute matches; its tick HUD leaves 24.8 KB
less arena than the ship), wireless `net-p8u`, and the lab variants of S2: the
16 KB heap squeeze `sq-gate3`, slow storage `slow2-*` / `slow8-*` (every 8 KB
part of a card read sleeps 2 / 8 ms: about 4 and 1 MB/s), the stack paint
`stk-gate3` / `stk-walk3`. Every gdb driver records a freeze-report trip
(`X STALL`); the report now covers every scene, every load and the boot (S5).

| run | what | result |
|---|---|---|
| 1P campaign | the 32 fighters (12, Metal Mario, 19 contents), level-9 walk player, 480 s a run | 31 to Master Hand or the ending, content 4 at stage 12 when its time ran out; 0 halts, 0 native failures, 0 trips; heap low-water 36,360 (content 19) to 75,792 |
| Training | the 32 fighters | 32 of 32 to the select (the last matrix's 3 probe timeouts gone); 0 native failures, 0 trips |
| Bonus practices | both boards, every fighter (64) | 64 of 64; 0 native failures, 0 trips |
| Metal Mario | his campaign stage and both boards | clean |
| Seeded fuzz | seeds 1-3, 10 random matches each (roster, costumes, levels, stage, rules, items, teams) | 30 matches through Results, 0 failures, battle heap low-water 46,600 at the least |
| VS rematch laps | the walk's VS route (character select tour with its 3D previews, stage select, match, Results, back), 50 laps | 50 matches through Results, 0 halts, 0 native failures, 0 trips; battle heap low-water 92,996 at the least and no drift (the first ten laps 107,576-112,264, the last ten 110,000-112,056) |
| Stage select, every stage | the walk's stage-select cursor steered to each of the 16 VS stages (`gNdsMenuShellSssWalkTargetGkind`), a lap each | the cursor crossed the grid to every stage, its preview, the match on it and Results; 0 native failures; battle heap low-water 95,152-114,984 |
| 4P soaks, 5 min | m1-m8, every fighter, every item at Very High | all eight through Results (9,243 frames), 0 halts, 0 native failures, 0 trips; heap low-water 41,648 (m7) to 86,776 on the soak ROM |
| 4P soaks, 30 min | heavy roster and the cast on Hyrule Temple and Yoshi's Island, every item at Very High | all four through Results at 54,243 frames, 0 halts, 0 native failures, 0 trips; heap low-water 49,168-55,992; the source pools take 2.6-6.4 KB in the first five minutes and 1.3-4.2 KB in the next 25 (flat, against P7's 14.8-19.8 KB every five minutes) |
| Wireless | the classic roster on 2 consoles (`net-p8u`) and on 2 consoles with 1 MB/s cards (`net-slow8`), 3 matches a run; the four heavy mixes (Hyrule Castle and Sector Z, a human on every console's port and level-9 CPUs on the rest, every item at Very High, five-minute matches) in sessions of 2 (`net-p8u`), 3 and 4 consoles (`net-p8v`), 4 matches a session | every console through every match, 0 desyncs, 0 aborts, no fault or freeze-report trip; heap low-water 29,996 (2 consoles, mix C on Hyrule Castle), 44,588 (3), 59,608 (4); the lockstep's longest wait 531 VBlanks (8.9 s, one guest mid-match on 3 consoles: melonds-mp runs every console in one process and their clocks drift), on the slow cards 640 at the first gate for the guest's load (the lockstep aborts at 30 s) |
| Heap squeeze | 16 KB taken at each battle's first frame: heavy roster and mixes A-D on Hyrule Temple, Congo Jungle, Saffron City, Sector Z, Yoshi's Island | 25 of 25 to the end, 0 native failures; lowest heap 46,716 with the 16 KB gone (the heavy roster on Hyrule Temple; 62,068 without); Hyrule Temple's whole stage program (57,400 B) in every squeezed roster |
| Slow storage | load ledgers at 4 and 1 MB/s; the gate at 4 MB/s (criterion B); the 1P Polygon Team stage and a Yoshi win at 1 MB/s | ledger at 1 MB/s: VS battle to Results 313 VBlanks (5.2 s), character select to stage select 279-299 (4.7-5.0 s), Results to character select 155; at 4 MB/s 106 / 90-96 / 54 (normal: 36 / 27-31 / 20). Polygon Team to the ending and two Yoshi wins through Results at 1 MB/s: 0 native failures, 0 trips. The gate at 4 MB/s (heavy roster and mix A on five stages): replay digests IDENTICAL to the normal card's, 0 native failures, lowest heap 49,756; motion misses pushed 3-11 frames a match past two VBlanks (73 in 10 runs, against 6 in 96 at the normal speed) |
| Stacks | paint on the gate (the heavy roster and mixes A-D, Hyrule Temple, each through Results) and the walk (VS laps, Kirby's campaign) | every stack at least 25% free: the DTCM hot stack 4,516 of 6,144 B (26.5%, the heavy roster and every mix), the game thread at most 10,404 of 16,384 (36.5%, mix B; the heavy roster 10,236), the GObj threads at most 984 of 4,096 (76%; objman's guard word skipped, `12c3695ef79`), the relay threads 94-96%, the main thread's DTCM stack about 50%, IRQ 73.4%, SVC 75% |
| CPU and cast exit set | `gate-p8u`: heavy roster, mixes A-D and the cast on the 16 VS stages (96 runs) | replay digests IDENTICAL to `xf` on all 96; 0 native failures; lowest heap 44,456; Hyrule Temple's whole program with every roster; motion reads pushed 6 frames in 5 runs, all mid-match (the misses the owner accepted) |
| Freeze report (S5) | forced trips in every scene class; real hangs (the game thread spun by gdb) | trips in the title, mode select, VS mode, character and stage selects, battle, Results, the 1P select, intro card, stage and stage clear; real hangs tripped in the character select after 3.7 s, in the battle's fighter loads after 20.8 s and before the first present after 20.0 s, the report naming the build id, scene, stage, roster and heap |
| Open rows (S6) | reproduction attempts | the Results freeze after a Yoshi win (four matches; two more on a 1 MB/s card), Master Hand stiff, Palutena's Results dress: not reproduced; Final Destination's shooting stars and boss backgrounds still not drawn (parked, the owner's "for later") |

Across the matrix: 0 crashes, 0 freezes (no freeze-report trip in any run),
0 desyncs, 0 native failures; the heap low-water stays above 25,600 everywhere
(29,996 at the least, the two-console heavy mixes on the wireless lab ROM;
36,360 on the ship, content 19's campaign; 41,648 on the soak ROM, which has
24.8 KB less arena); every stack keeps at least 25% free; the source pools
flatten. `quick_check.ps1` passes on the final tree (host 734 of 734, the five
configurations, the heavy roster's tick streams IDENTICAL on Hyrule Temple,
Congo Jungle and Yoshi's Island), and again on `9c1810792c2` after the exit check's
readability batches.

Probing notes from this pass: the soak and sweep runs need wall-clock caps that
allow for a loaded host (12 emulators at once doubled a 5-minute match's
time); a job's `Invoke-Expression` does not see the job's own parameters (a
whole queue once ran on slot 0); a seeded build directory holds its seed's ROM
until its own make replaces it. Until 2026-10-26 the four-console runs were one
pair and two lone hosts: the autopilot joins only as `melonDS2`..`melonDS9`, and
melonds-mp named instances 2 and 3 `melonDS` (`wireless_lag.ps1` now names them
and prints the session's roles). The first real three-console session then
stalled at the character select after its first match: the lab sweep made the
third console's port a CPU, which the host resets and the autopilot never picks
again (`83230709c6f`, lab code only).

## P7 audit (2026-10-20)

The goal asks for every mode 100% working on every fighter: 1P/VS character
select (3D previews), the 1P campaign, both bonus practices, Training, the
stage select, any 4-player match with all items for 5 minutes (and 2-4 player
multiplayer), Results and back to the rematch. This audit drives each of them
on the current tree, every fighter, and records halts, native failures,
event-script ledger refusals, lean declines and the general heap's low-water.

### Method

Scripted emulator runs on ship-layout ROMs, one probe per runner slot (each
slot has its own SD image, so four ran side by side), gdb on each:

- **Walk ROM** (`walk-u10`, then `walk-u11`, `walk-u13` and `walk-u16` with the fixes below: `TARGET=smash64ds`
  with every content, P5 and `NDS_P2_MENU_WALK=1`, the shipping layout) drives
  the real menus: Mode Select, the 1P / bonus / Training / VS selects, the stage
  select, the battle, the interstitials.
- **Soak ROM** (`build-soak-s31`: the gate's ship-layout four-CPU target with
  `NDS_R2_SOAK_MATCH_MINUTES=5`) for the 5-minute 4-player matches. Its tick HUD
  costs 24,832 B of arena against the play ROM, so its heap low-water reads that
  much below what ships.
- At every scene entry: the scene, the heap low-water of the scene that ended
  (`gNdsTaskmanGeneralHeapFreeMin`, reset per scene), native failures
  (`gNdsRendererNativeFailure`), lean declines, event-script refusals. Breakpoints
  on the data-abort vector, the malloc-overflow halt and the first native failure
  (with a backtrace).

Scratch drivers: `audit/campaign.ps1`, `soak.ps1`, `bonus.ps1`, `training.ps1`,
`vswalk.ps1`, `mm.ps1`; multiplayer `tools/mplag.ps1` (two linked consoles,
melonDS-mp).

### Results

#### 1P campaign, every fighter

The walk plays the whole ladder (route 1) from stage 1 through Master Hand,
the Congratulations screen and the staff roll, 9 minutes a run, on
`walk-u13` (fixes 1 and 2 below); Sonic, King Dedede and Mr. Game & Watch
again on `walk-u15` (fix 5). The walk's player is a level-9 CPU: the four
"time cap" rows lost to Master Hand, continued and were still fighting him
when the run ended.

| fighter | reached | lowest heap (stage) | native failures |
|---|---|---|---|
| Mario | staff roll (completed), 1 continue | 26,120 (Yoshi Team) | 0 |
| Luigi | Congratulations | 30,744 (Yoshi Team) | 0 |
| Donkey Kong | Congratulations | 29,288 (Yoshi Team) | 0 |
| Link | Congratulations | 37,552 (Yoshi Team) | 0 |
| Samus | Congratulations | 30,416 (Yoshi Team) | 0 |
| Captain Falcon | Congratulations | 45,704 (Yoshi Team) | 0 |
| Ness | Congratulations | 33,536 (Yoshi Team) | 0 |
| Yoshi | Congratulations | 31,256 (Yoshi Team) | 0 |
| Kirby | Master Hand, 1 continue (time cap) | 42,000 (Polygon Team) | 0 |
| Fox | Congratulations, 1 continue | 38,480 (Yoshi Team) | 0 |
| Pikachu | Congratulations | 28,864 (Yoshi Team) | 0 |
| Jigglypuff | Master Hand, 1 continue (time cap) | 34,208 (Yoshi Team) | 0 |
| Metal Mario | Master Hand, 2 continues (time cap) | 50,712 (Yoshi Team) | 0 |
| Falco | Congratulations | 45,736 (Giant DK) | 0 |
| Ganondorf | Congratulations | 32,624 (Giant DK) | 0 |
| Wolf | Congratulations | 43,644 (Polygon Team) | 0 |
| Bowser | Congratulations | 32,500 (Giant DK) | 0 |
| Marth | Congratulations | 33,452 (Yoshi Team) | 0 |
| Roy | Congratulations | 41,296 (Yoshi Team) | 0 |
| Wario | staff roll (completed), 1 continue | 36,996 (Giant DK) | 0 |
| Peach | Congratulations | 35,300 (Yoshi Team) | 0 |
| Crash | Congratulations | 44,344 (Yoshi Team) | 0 |
| Lanky Kong | Congratulations | 33,004 (Giant DK) | 0 |
| Sheik | Congratulations | 37,496 (Yoshi Team) | 0 |
| Sonic | Congratulations | 34,152 (Polygon Team; Yoshi Team 24,584 before fix 5, 42,440 after) | 0 |
| King Dedede | Congratulations | 40,960 (Giant DK; Yoshi Team 27,948 before fix 5) | 0 |
| Mad Piano | Congratulations | 46,232 (Yoshi Team) | 0 |
| Meta Knight | Master Hand, 2 continues (time cap) | 36,780 (Yoshi Team) | 0 |
| Mr. Game & Watch | Congratulations | 45,404 (Yoshi Team; 27,516 before fix 5) | 0 |
| Snake | Congratulations | 42,744 (Polygon Team) | 0 |
| Ike | Congratulations | 33,352 (Yoshi Team) | 0 |
| Palutena | Congratulations | 37,856 (Polygon Team) | 0 |

The Yoshi Team is the tightest stage for most rows above (`walk-u13`, the
lean caches' 12 KB margin); fix 5 lifts every row's Yoshi Team low by about
12 KB.

#### 4-player matches, 5 minutes, every item at Very High

Four CPUs, every fighter once, a stage each; every match ran its 5 minutes
(9,243 presented frames) to Results (two through Sudden Death first).

| match | stage | fighters | battle heap low-water (soak ROM) | native / lean / ledger |
|---|---|---|---|---|
| m1 | Peach's Castle | Mario, Fox, Donkey Kong, Samus | 46,296 | 0 / 0 / 0 |
| m2 | Sector Z | Luigi, Link, Yoshi, Captain Falcon | 34,348 | 0 / 0 / 0 |
| m3 | Congo Jungle | Kirby, Pikachu, Jigglypuff, Ness | 38,048 | 0 / 0 / 0 |
| m4 | Planet Zebes | Falco, Ganondorf, Wolf, Bowser | 40,792 | 0 / 0 / 0 |
| m5 | Hyrule Castle | Marth, Roy, Wario, Peach | 28,568 | 0 / 0 / 0 |
| m6 | Yoshi's Island | Crash, Lanky Kong, Sheik, Sonic | 24,056 | 0 / 0 / 0 |
| m7 | Saffron City | King Dedede, Mad Piano, Meta Knight, Mr. Game & Watch | 25,200 | 0 / 0 / 0 |
| m8 | Mushroom Kingdom | Snake, Ike, Palutena, Mario | 41,464 | 0 / 0 / 0 |

m6 and m7 dip under 25,600 on the soak ROM. That ROM starts a battle 24,832 B
poorer than the shipping layout -- m6 had 43,856 B free at its first frame,
too little for any lean spare -- and the source's object pools then took
19,800 B over the five minutes (issue 5). In the shipping layout those 24.8 KB
go first to the lean caches, which leave 25,600 + 24 KB, so the same match
bottoms out near 31 KB.

#### Bonus practices, every fighter

Break the Targets and Board the Platforms through the native bonus select, a
fresh SD image, the twelve, Metal Mario and the nineteen contents in turn: all
64 boards loaded, played and returned to their select with 0 native failures;
lowest board heap 86,628 (Jigglypuff's Board the Platforms). The run met the
source's unlocks on the way (Luigi's challenge after the eighth starter's
targets, then his fight and message, back to the practice; the Sound Test's
message and the return to the title, as the source routes it), and found the
bug below. Each content's 3D preview drew on its select
(`artifacts/visibility/p7-walk/bonus-select-sheet.png`).

#### Training, every fighter

Every fighter (the twelve, Metal Mario, the nineteen contents) through the
Training select, each on a different VS or P5 stage with the next fighter as
the CPU, out to the Training select again: 32 of 32, 0 native failures,
lowest heap 35,480 (Mr. Game & Watch on Dinosaur Land).

#### Multiplayer

Two linked consoles (melonDS-mp), the lobby autopilot through VS Mode, the
shared character select, the host's stage select, the match, Results and the
rematch:

- Four 5-minute matches of two humans and two level-9 CPUs, the four heavy
  content mixes in turn (Bowser, Crash, Ike, Dedede; Sonic, Lanky, Meta
  Knight, Wolf; Ganondorf, Peach, Snake, Kirby; Marth, Roy, Sheik, Mr. Game &
  Watch), every item at Very High, Hyrule Castle and Sector Z: 0 desyncs,
  0 aborts, heap low-water 31,100 (`NDS_NET_LAB_SWEEP_REPRO=3`).
- Re-run 2026-10-21 on the dead-byte lending (`d6a78692b1a`, ship-config
  lab ROM `net-rep3b`, the same four mixes and settings): 0 desyncs, 0 aborts
  on both consoles, host heap low-water 47,728 after three matches (was
  31,100).
- Three 1-minute matches (the sweep): both consoles load the selected stage in
  150-153 VBlanks (2.5 s) and start within a frame of each other. The owner's
  "client lags the host loading the stage" is not in the game
  (docs/BUG_NOTES.md).

The first stress run stopped at the character select after its first match:
the stress descriptors play contents a fresh save keeps locked, and the select
cleared those picks on the way back, so the host's START never took. Lab
builds of the autopilot now see every fighter open (`ndsP7DevOpen`), as the
other lab builds do; a player can only pick an unlocked fighter.

### Issues found

1. **A content's records counted as its parent's in the source's unlock tests**
   (fixed, `fb1b096b36d`). During a content's or Metal Mario's practice or
   campaign run the parent's 1P row holds the player's (P7 C3), so the source's
   tests over every fighter's row read the content's clears as the parent's:
   the bonus pass opened the Sound Test on Falco's Board the Platforms while
   Fox's own board stood at 8 of 10. The Sound Test's test now runs with the
   parent's own row in place; Luigi's challenge and Mushroom Kingdom's message
   are withdrawn when only the player's row supplied the parent's clear.
   Witnessed both ways on `walk-u11`.
2. **Heavy contents ran the campaign's Giant Donkey Kong stage 12-13 KB from
   the heap's end, and Bowser's ending room went undrawn** (fixed,
   `ce34551ba4c`).
   Ganondorf's low-water there was 12,900 and Bowser's 12,592 (the first
   battle frame of Bowser's: 14,980), against 39,800-104,128 for the twelve
   and the other contents so far; Bowser's ending movie then logged 25,992
   native failures (STAGE, NO_PROGRAM, MVCommon root 0x5A18): the room's
   baked table (`room_baked.bin`, 22 KB plus a 16 KB margin) is admitted only
   with that much heap free after the ending fighter's files, and Bowser's
   left less, so the desk, books, lamp, pencils and tissues drew nothing.
   Both are the same shortage: every 1P battle kept the overlay's whole 73 KB
   1P head resident, of which a stage runs only its own part. The head is now
   five output sections -- the core (the manager and the 1P Game, 15,040 B),
   Giant Donkey Kong's motion table (2,656), the Fighting Polygon Team's
   (30,880), Master Hand's code and table (16,384), the bonus boards' and Race
   to the Finish's code (8,672) -- and a battle lends every part but its own
   (58,592 B more on an ordinary stage; a second loan range covers the parts
   before a kept one; Race to the Finish runs Polygons, so it keeps their
   tables beside its own code); the ending lends all five. The continue
   screen keeps them -- the manager goes from it straight back into the stage
   it continues, and the first try (lending there too) data-aborted Wario's
   Master Hand retry. After the fix: Ganondorf 32,624 and Bowser 32,500 at
   Giant Donkey Kong, Bowser's ending 0 native failures, Wario's forced
   Master Hand loss continued and won.
3. **Heap under the floor in two soak mixes on the lab ROM** (m6, m7 above):
   the soak ROM's 24.8 KB less arena plus the pool growth of issue 5; in the
   shipping layout the lean caches leave the floor and 24 KB.
4. **Walk tooling** (not the game): the bonus walk boards 8-9 of Fox's ten
   platforms; Metal Mario's walk portrait is his kind (13), so the first
   campaign and bonus passes ran him as Mario (re-run in `mm.ps1`).
5. **Long battles ran the heap under the floor after the lean caches took
   their share** (fixed, `027a3a964b0`). Sonic's campaign
   Yoshi Team bottomed at 24,584. A census of every allocation from that
   battle's first frame: Sonic's deferred entry plane (75 KB), the lean
   texture memo, the lean pool (107 KB, six slots) and four lean spares
   (17.7 KB each) took the heap down to the caches' floor, 25,600 + 12 KB;
   then the source's own pools (GObjs, DObjs, XObjs, MObjs, SObjs, processes)
   grew 13,784 B more as the Yoshis came in and at COMPLETE!. A five-minute
   four-player match grows the same pools 14,780 B with items at the default
   rate and 19,800 B at Very High (Yoshi's Island, Crash, Lanky Kong, Sheik,
   Sonic): the 12 KB margin set on 2026-10-18 was a one-minute match's. The
   lean caches now keep 24 KB: Sonic's Yoshi Team low 42,440, Dedede's
   45,804 (was 27,948). The gate pays nothing measurable for it
   (`build-sweep-s34` against s27: cast Hyrule Temple P95 1,216,064 vs
   1,215,616, Saffron 1,215,552 vs 1,214,720, Ike mirrors 1,300,096 vs
   1,303,872) and every replay digest holds (four Bowsers differ from s27
   since the owner's p7h balance, `c9228f1817b`; s31 and s34 match).

### Still open against the goal

Owner answers, 2026-10-20 (`docs/OWNER_QUESTIONS.md`): the victory end poses
were never in question (the 1P card was: c4, shield rolled, `8e37a1646e7`);
the up smash column stays at the drawn pillar; the fan speed is the source's;
the wireless lag was seen on two DS units with different SD cards; the old
machinery goes (`docs/OLD_MACHINERY_DELETED.md`).

- **Motion reads after GO.** The owner replaced "0" with: a motion read after
  GO never pushes a frame past two VBlanks. A four-fighter match still reads
  clips from the card (361 misses in a 1,960-frame cast match on Hyrule
  Temple: four movesets do not fit the heap's motion cache); the gate ROM
  rings each frame's storage wait (`STRD`, `e383dd324d6`) and
  `scripts/p7/check_motion_read_push.py` counts the frames a read pushed past
  two VBlanks. `build-sweep-s35`: cast on Hyrule Temple, Saffron, Sector Z
  and Dream Land, Ike mirrors on Hyrule Temple, Bowser mirrors on Saffron --
  203-300 frames a match with a read, 19-88 frames past two VBlanks, 11-48 of
  those with a read, **0 pushed by it** (each would be late without its
  read). Met on those six; the worst-case sweep carries it from here.
- **Four-CPU WORK P95** (docs/archive/optimization/P7_P4_ROSTERS.md): the owner set the
  cast gate at 1,250,000 (2026-10-20; >=95% within two VBlanks kept), which
  the cast meets on every stage (1,232,640 at worst, Hyrule Temple); the heavy
  4-identical mirrors are still over their 1,250,000 / 90% target.
