# P3 Local Multiplayer: Implementation Status

The plan is `Smash64DS_Multiplayer_Plan.md` (owner document). This file
records what exists, how it is tested and what is still open. Started
2026-10-06 on the owner's decision to begin P3 before the P2 P95 pass.

## What is built

| Piece | Where | State |
| --- | --- | --- |
| Radio (transport T1) | `src/nds/arm7/nds_net7_module.c`, `nds_net_arm7.c`, `linker/nds_arm7_net7.ld`, `include/nds/nds_net_link.h` | Works in the two- and four-instance harness: 0 loss over 380 exchanged packets |
| ARM9 link layer | `src/nds/net/nds_net_link.c` | Loads the radio module, starts/stops it, moves packets through the rings; no sleep while the radio is up |
| Lockstep | `src/nds/net/nds_net_session.c`, seams in `src/nds/r2/nds_r2_battle.c` | Whole matches with 0 desyncs: 4 consoles (4 humans), 2 consoles with 2 CPUs and every item on all nine VS stages, and Team Battle in every layout (evidence below) |
| Sync check | `src/nds/net/nds_net_session.c`, `src/port/nds_replay_digest.c` | Digests of every second tick compared (the replay digest plus the battle state's results fields); the terminal tick's digest is compared before Results; a difference, a setup difference or 10 s without progress ends the match as NO CONTEST with a reason |
| Build identity | `scripts/nds_net_build_id.py`, the ROM recipe in `Makefile`, `nds_net_lobby.c` | `net/build.id` (8 bytes of SHA-256 over the ARM9/ARM7 load images and NitroFS); rooms of another build are listed but refused |
| Lobby protocol | `src/nds/net/nds_net_lobby.c`, `include/nds/nds_net_lobby.h` | Rooms, join, 30 Hz snapshots (slots, cursors, the host's unlock mask, rules and every player's name) and proposals, start handshake, rematch, leaving a room or a running match |
| Lobby UI | VS Mode's VS START value (OFF/HOST/JOIN, `nds_menu_shell_mode_vs.c`), `src/nds/net/nds_net_ui.c` (lower screen), the character select (`nds_menu_shell_css.c`) and stage select (`nds_menu_shell_sss.c`) | Every human's cursor, token and 1P-4P art on every console; costumes and teams; every player's name and ready state and the host's rules on the lower screen; guests watch the stage select |

### Radio

Calico's own Mitsumi driver (`libcalico_ds7`'s mwl objects, not vendored) runs
in infrastructure mode under the game BSSID `02:53:36:34:44:53` with no access
point. Every console broadcasts data frames marked FromDS, which that mode's
receive filter accepts, and the module marks the station associated so the
driver delivers them. One radio hop between any two consoles.

The module replaces Calico's receive drain (`src/nds/arm7/nds_net7_mwl_rx.c`,
which defines all four of `mwl_rx.o`'s public functions so the library's copy
is never linked). Calico's drain allocated a pool buffer for every data and
management frame and queued it for a later task on the same thread, retrying
forever when the pool ran dry; only those later tasks free buffers, so a burst
larger than the pool deadlocked the radio thread, and any broadcast
deauthentication from a nearby access point reset the forced association.
Both need real-world radio traffic and never happen in melonDS: on an
original DS and a DS Lite the link went silent about 90 s into a match and the
match ended as "Connection lost" (owner, 2026-10-07, play-1007b). The new
drain reads only data frames, into one static buffer, hands each straight to
the RX ring, skips every other frame in place, and never allocates or waits;
the pool now serves TX only. `src/nds/arm7/calico_mwl_common.h` is Calico
1.2.0's internal driver header, vendored unmodified for the state layout.
On the same two consoles the new drain played through (owner, 2026-10-07,
play-1007c: "works much better now").

The module (code + BSS, 14 KB; 21 KB with Calico's drain and RX pool) lives in the homebrew bootstub area at
`0x02FF4000`; the packet rings are at `0x02FFA000`. That area is uncached on the
ARM9 and above the ARM9 heap, so the arena is unchanged. The ARM9 loads
`net/net7.bin` from NitroFS only when a session starts, so offline play never
touches the radio. Loading it overwrites the loader's return stub, so a
console that has used wireless cannot exit back to its loader menu.

### Lockstep

Ticks are what the consoles agree on (since 2026-12-22; until then pairs of
ticks, which held every wireless match at 30 frames a second). At the gate of
tick t a console samples its pad for a tick one to four ahead (its input delay,
below), broadcasts every record a peer has not acknowledged, runs the tick only
once it holds that tick's record for every human port, and broadcasts again
behind the tick. A wait looks for the
missing record every 0.24 ms for three VBlanks, then once a VBlank; nothing
runs meanwhile and the last frame stays on screen, and after 20 VBlanks the
lower screen says so. Records travel in the existing controller playback pads,
so the source's own input pipeline derives the edges. Only the host's START
reaches the game, so only the host can pause. The seed is installed at the VS
battle scene start, before its setup draws a random number.

The input delay is each console's own (since 2026-12-22; a fixed 50 ms before,
67 until that day). No peer needs to know it: a peer only waits for the record
of the tick it has reached. In a new room it is one tick, 17 ms (two until
2026-12-23). Every INPUT packet says which tick its sender is at and which
records it holds, and a console that waits past a VBlank sends again, so each
console sees when a record it had sent in good time still cost a peer a frame.
Two of those in ten seconds make its delay a tick longer, up to four (67 ms); a
minute without one makes it a tick shorter again, that time doubles with every
rise, and the room's next match begins with what the last one has found
(`ndsNetDelayHeard`, `ndsNetDelayAdapt`).

Every packet goes out twice (since 2026-12-23): at the gate, and with the same
records behind the tick, some milliseconds later. What one loses the other
nearly always brings, and that is what makes one tick of delay enough.
`scripts/net/test_net_lockstep_model.py` has a model of the battle loop, its
frame queue and the link around the game's own rules. Late pictures a console in
100 seconds, by that model, two consoles whose pictures take nine tenths of a
VBlank:

| Lost | Two ticks, once (before) | One tick, once | One tick, twice (now) |
|---|---|---|---|
| 3% of the packets | 0.1 | 4.2 | 0.4 |
| 10% of the packets | 4.4 | 18 | 1.1 |
| 10% of the time, 5 ms each | 56 | 24 | 1.6 |
| 1% of the time, 25 ms each | 0.4 | 11 | 5.7 |
| 10% of the time, 25 ms each | 23 | 19 | 19 |

In step (since 2026-12-23). The console that loads faster is at the first tick
first, waits there for the others' records, and used to stay as far ahead of them
as their input delay let it: it found the next record missing at nearly every
gate of the match and waited 7 ms for it, which left it half of a frame's time,
and every lost packet cost it a wait. The packets say which tick their sender is
at. A console that is two ticks or more ahead of the slowest at every one of
twelve gates shows one picture a VBlank longer, and does so again while it still
is (`ndsNetLeadNote`, `gNdsNetHolds`). That happens at most a few times at a
match's start. A smaller lead is left alone, so two consoles never take turns.
The model has two to four consoles, and one that stumbles all the time. On a link
that jitters a console may stay just short of that rule for minutes and wait 2 to
4 ms at some gates; the frame queue covers it. A second rule that counted such
waits was tried in the model and left out (2026-12-23): it spares waits, but each
hold is a picture shown twice itself, and a player would see no fewer of them.

How many ticks a console draws in one frame is its own affair, by its own
clock (`docs/HOW_IT_WORKS.md`, Timing): one short of time shows 30 frames a
second while the others show 60. For that a tick must compute the same whether
or not a draw follows it, so in a wireless match every tick evaluates the
fighters' joints and steps the material animations, which offline a frame's
first tick of two leaves to the second (`ndsHostBattleExactTicks`,
`src/port/taskman_seam_battle_host.c`). A frame of one tick pays nothing for
it. A draw, in turn, must leave nothing behind that a tick reads. Proof: with
the poke `gNdsBattleExactTicks` the replay digests of ten matches are the same
tick by tick at one tick a frame, at two, and with automatic pacing (24,000
ticks, none different).

After every second tick the net digest is folded and compared with each peer's:
the
replay digest (`src/port/nds_replay_digest.c`, in every ROM) plus what the
match's end and Results read from the battle state -- game status, the timer,
and each player's stocks, place, KOs, falls, self-destructs, damage tallies,
combo counts and stale-move queue -- and plan 7.3's wider coverage: the
stage's moving collision (every yakumono transform and speed, which
mpcollision reads) and the hazard state each venue's ground update keys on
(Whispy's wind, the clouds, the bumper, the barrel, the acid, the tornado, the
Pokemon door, the Arwing, the scales, the POW block), and the item and weapon
fields the rules read beyond kind and position (owner, team, facing, ground
state, damage, velocity; for items also lifetime, ammo and hold/throw/pickup
state). It folds values only, never a pointer, since the arena's address may
differ between consoles; cosmetic timers stay out. Every folded field must be
set for every instance before it is read: the item structs are cleared at
creation, the weapon structs come from a pool that is never cleared (so a
weapon's `lifetime`, which only some kinds set, is not folded), and the stage
state union is cleared at every scene entry (`ndsSceneManagerEnter`): a
stage's InitAll sets only the fields it starts with (Hyrule's twister speed
and waits are first written when it moves), and the DS links every stage for
the whole run, so the rest kept the previous scene's bytes -- which differ
between two consoles whose last match ended on different ticks, as it does
when a guest leaves. Only net matches fold the extra fields, so
the replay digest every performance gate compares is unchanged. The first
digest also carries the general heap's size and how much of it setup
used (they decide the source's GObj latch), so consoles whose arenas differ
stop at once. The size goes by the card, so since 2026-12-24 every console's
battle takes the least one's (`ndsNetBattleArenaBytes`). A difference ends the match within a few ticks, naming the
first tick ("Out of sync at tick N" or "The consoles' setups differ"). Thirty
seconds without progress end it as "Connection lost"; whoever waits may leave
sooner by holding START. When the battle ends, every console
compares its terminal tick's digest with every peer's before Results publish a
winner. One that has compared all of them says so in its packets and goes on
sending its own until every peer has said the same, for two seconds at most, so a
radio dropout at that moment costs no finished match (2026-12-23; until then it
sent for 12 VBlanks and left: in the simulation of `scripts/net/test_net_battle_end.py`
39 of 627 dropouts at the end were a NO CONTEST, now none). A difference, or a peer
that stays away for three seconds, shows NO CONTEST and everyone returns to the
lobby.

START pauses for the host alone, with one exception the source makes itself:
a fighter KO'd in a team Stock match takes a stock from a teammate with START
(`ftCommonSleepProcUpdate`, ftcommonsleep.c:77), and the source's pause
trigger passes that port over (ifcommon.c:2920). A guest's START is installed
exactly then (`ndsNetStartIsStockSteal`); the trigger runs before the tick's
fighters, so the state read at install is the state it reads. Otherwise a
guest's START is its Leave command: holding it for two seconds leaves the
match (the lower screen says so on the first press). Its LEAVE, like the host
closing the room, ends the match for everyone as NO CONTEST; the host drops
that player from the room and the leaver's console closes its session.

A console in a wireless room does not sleep: closing the lid leaves the game
running (`pmSetSleepAllowed`, restored when the radio stops).

### Lobby

VS Mode: the VS START button carries a value word, the way the rule button
carries TIME/STOCK -- OFF, HOST or JOIN, changed with left/right (with the same
blinking arrows) and confirmed with A/START. OFF is the ordinary VS START; HOST
opens a room and goes to the character select; JOIN holds the tab white while
the console looks for a room and joins the first open one running its own
build (another build's room is never asked; one that is full, at its stage
select or playing is asked when it opens again); B gives up. The words are set in the source's own
menu font (MNCommonFonts) at twice its size, baked into the button's states
(`generate_mn_ui_kit.py` NET_START_SURFACE_SPECS). A caption under VS Options
says what the value means (owner, 2026-10-07): "WIRELESS / MULTIPLAYER OFF",
"HOSTING WIRELESS / MULTIPLAYER ROOM", "JOINING WIRELESS / MULTIPLAYER ROOM",
white with a black drop shadow in the same font and size, two lines that
continue the buttons' staircase (NET_HINT_SURFACE_SPECS; the menu re-blits it
the frame after VS START's own state). The character select is the lobby. Each console's cursor sits on its own port, and every other human's
cursor (hand state and player tag) and token are drawn where their owner last
put them; the host publishes all four slots and each guest proposes its own,
30 times a second. The host owns CPU slots, kinds, mode, levels and START;
each guest owns its token, its team and its costume. A guest's costume press
travels as a count that the host turns into the source's costume change, and
every console shows the costume the host resolved. Remote humans use their
own 2P-4P cursor tags, tokens and panel tags: that art ships in its own 10 KB
pack (`menus/mn_ui_kit_net.bin`) and loads over two images the character
select never draws, because the OBJ bank has under 1 KB free.
While a search has to wait the caption says why (2026-12-23, NET_WAIT_LINES):
"MATCH IS RUNNING / YOU JOIN NEXT", "THE ROOM IS FULL / PLEASE WAIT", "ROOM HAS
ANOTHER / GAME VERSION". A host sends no snapshot while it plays, so the search
listens for lockstep packets too, and for packets of another protocol
(`ndsNetJoinSees`, `scripts/net/test_net_join_search.py`). Before, JOINING stood
there for the whole match, or for ever, and a guest who asked in the moment the
host went to the stage select was refused for the whole search.

When everyone has picked, the host's START goes to the stage select; guests
follow and watch the host's cursor. The host's confirm starts the match in two
phases. It offers START (the descriptor, `NdsMatchConfig` and transfer-state
handicaps, and the seed, which names the round) until every guest ACKs that
round, for up to 5 s, then sends its verdict a dozen times: GO, and every
console enters the same battle, or CANCEL, and everyone stays in the lobby
("A player did not answer."). A guest that accepted a round keeps ACKing it
and waits in the lobby for the verdict; the host's first lockstep packet counts
as GO, its next lobby snapshot as CANCEL, and 20 s of silence cancels too. An
ACK, GO or CANCEL of a withdrawn round decides nothing. Until 2026-10-07 the
guest went to battle on START itself, after one or two ACKs, so a burst of
loss over those ACKs left the host back in the lobby and the guest alone in a
match that ended NO CONTEST (owner, hardware: Yoshi vs Kirby, Sector Z).

START itself counts down for thirty tics, as the source's does, and the others go on
choosing meanwhile: one may put the fighter back, or a player may come in who has
none yet. Until 2026-12-23 the match then had a player without a fighter, and every
console in the room crashed while it loaded. The host asks again in each of those
tics whether all are ready and withdraws the start if not, and nobody offers or takes
a match with an empty player (`ndsNetConfigPlayable`,
`scripts/net/test_net_start_ready.py`). Results return
everyone to the lobby for a rematch; a player still on Results is not ready
until they are back. The lower screen lists every player by firmware name
with "ready" once their token is down, and one line of the host's rules (rule,
time or stocks, item rate, team attack): the character select has no rule
panel of its own, and a guest never sees the host's VS menu. The host's save
unlock mask travels in every snapshot, so the stage select locks the same
cells on every console (plan 7.1); a guest's own save is never written by it.

### Team Battle, rules and items (audit against the source, 2026-10-07)

- Commit: `ndsMatchConfigApply` (`src/port/nds_match_config.c`) is
  `mnPlayersVSSetSceneData` (mnplayersvs.c:4379-4423) field for field: `player`
  is the team in Team Battle, `color` is `dIFCommonPlayerTeamColorIDs[team]`
  (Red 0, Blue 1, Green 3), `tag` is the port for humans and CP for CPUs. The
  descriptor carries all of it, plus team attack, item switch and rate,
  damage ratio, handicaps, time and stocks; a guest's own VS options never
  reach the match.
- Lobby rules: a player picks their own team, the host also picks for CPUs;
  the host resolves team costumes and shades with the source's own helpers
  (`ftParamGetCostumeTeamID`, `mnPlayersVSGetShade`); READY is refused while
  every picked fighter is on one team (`mnPlayersVSCheckReady`).
- Battle: friendly fire and team hit checks are the imported source
  (`ftmain.c`, `itprocess.c`, `wpprocess.c`, `ftcomputer.c`); the port's
  wrappers call it. Team Stock's stock steal works over the link (above).
- Presentation: player tags take the player's colour (`players[].color`,
  `nds_ifcommon_oam.c`), costumes the team costume, Results the source's team
  screen ("GREEN WINS!"). The lower HUD's damage-meter badge is the source's
  emblem (`ft_sprites->emblem`, ifcommon.c:929-951) tinted with the stage's
  emblem colour for the player's colour -- the team's in Team Battle -- behind
  the digits (`nds_battle_hud.c`, baked from the loaded sprite once per
  battle). It replaced a 16x15 CSS portrait the P2 HUD drew there. Two port
  bugs surfaced on the way: only Mario's and Fox's emblem sprites were
  byte-normalized (the other ten fighters, Metal Mario, the Donkey Kong icon
  and the Polygons' Master Hand icon are now), and a CPU's colour, which the
  source reads one past `emblem_colors` from the ground data's `unused` word
  (0xDCDCDC, light grey), read in native byte order as cyan.

### Freezes on hardware (owner, 2026-10-07, play-1007e)

"Sometimes a freeze occurs during a 2P match" (Donkey Kong against Luigi,
several stages, items on; the link also dropped and recovered by itself).
Nothing in the lockstep waits without a bound (a stall ends the match after
10 s), so a console that stays frozen is stuck outside it. Two things changed:

- **No halt on a music error.** Since the ARM7 took over BGM streaming (A8),
  the ARM9 halted the game for good whenever the ARM7 reported a stream error
  stop -- an underrun (a refill not ready by the seam), a failed storage read,
  or a full command queue -- and when the ARM7 refused a STOP or RESET
  (`ndsAudioBgmControlHalt` 5 and 4). Any of those freezes the picture and
  silences the music, and the radio adds load and SD traffic the offline game
  never had. The ARM9 now restarts the track instead (a new generation from
  the top, at most 16 times per play; `gNdsAudioBgmRecoveries`,
  `gNdsAudioBgmLastError`), and a refused STOP or RESET is counted
  (`gNdsAudioBgmCommandRefusals`); only an INIT the ARM7 rejects still halts.
  The source sets the BGM volume every tick of a timed match's last five
  seconds (`ifCommonTimerFuncRun`), 300 posts that each took a mailbox slot on
  the ARM7, and a full mailbox failed the stream: the ARM9 now posts only a
  change of the ARM7's 128-step channel volume, and the ARM7 treats VOLUME as a
  doorbell (the handler keeps the latest value, at most one VOLUME message
  waits). `scripts/sfx/test_bgm_service.py` covers a 40-post volume run and the
  queue-full failure.
- **A freeze report.** Playtest builds with `NDS_FREEZE_DIAGNOSTICS=1` arm a
  1 Hz watchdog on battle frames (from the first presented frame to the
  battle's end; the lockstep's wait for another console counts as progress).
  After 3-4 s without a finished frame it draws a report on the lower screen
  and keeps redrawing it every second: the interrupted PC/LR, the game
  thread's state and saved PC/LR/SP with up to six return addresses from its
  stack, the BGM halt/error/recovery counters, the ARM7's live BGM report
  sequence, storage requests, the net session state, batch and packets, the
  radio's frames sent and received, and the last eight breadcrumbs. It never
  halts the game: a frame that finishes marks the report RESUMED. The same
  builds print the radio's counters on line 20 while the lockstep waits, so a
  photo of each console during a dropout shows which side stopped sending or
  receiving. Lab: `NDS_NET_LAB_HANG=1|2` freezes the guest at batch 600 (a
  spin, or the game thread blocked on a mailbox) to check the report.

### Second report set (owner, 2026-10-07 evening, play-1007g)

Three photographs, three different faults (addresses resolved against the
play-1007g ELF):

- **Mushroom Kingdom: data abort in `EFGroundActorProcUpdate`** (fault address
  0xC3960240, four fighters, a Motion-Sensor Bomb going off at the time).
  Not a P3 fault: `dEFGroundDatas` has rows for the first eight stages only,
  and `efGroundMakeAppearActor` reads row 8 for Mushroom Kingdom. On the N64
  that row is the next table's first entries (`dEFGroundCastleParams`, right
  after the array): `effect_params` NULL, so no ground actor. In the port's
  layout the next object is `dEFGroundYamabukiEffectDescs`, whose second
  word (-300.0F) passed the NULL test; the actor built from it faulted at its
  first spawn, 100-266 s into any Mushroom Kingdom match (the soaks' one-minute
  matches never got there; the bomb was a coincidence). Fixed:
  `battleship_efground.c` declines the actor for a stage without a row, the
  N64's outcome.
- **Battle stall in the stage commit's DMA0 wait.** The game thread spun in
  `ndsFighterPacketDmaWait` (`ndsRendererCommitNativeStageSegment`): DMA0 was
  feeding the geometry FIFO and the geometry engine had stopped draining it
  (GXSTAT 0x08944200: 148 commands queued, busy, matrix stack busy), so the
  transfer never finished. Cause not known. Every DMA0 wait in the renderer
  is now bounded (`NDS_GX_DMA0_WAIT`, `ndsGxDma0WaitSlow`): after four frames
  the stall is recorded and cleared (DMA0 stopped, the command FIFO cleared as
  libnds `glInit` clears it, a matrix stack error acknowledged), so a frame's
  3D is lost instead of the console. The report's rows 19 and 21 show the
  count, GXSTAT, DMA0CNT, POWCNT1, DISP3DCNT, DISPCNT, VCOUNT and the site.
- **Battle stall waiting for a card read.** A status change loading an
  animation clip (`ndsR2AnimDirectReadEntry` -> `ndsAudioStorageReadCard`)
  blocked in `pxiSendAndReceive` with both PXI FIFOs empty: the ARM7 had taken
  the request and never answered, either because its storage mailbox dropped
  it or because the storage thread (priority 24, below the radio's 17 and 18)
  stalled. `pxiEndReceive` has no timeout, and Calico's PXI mailbox handler
  drops a word that finds the mailbox full (it ignores `mailboxTrySend`'s
  result). Synchronous reads now go out as `READ_CARD_ASYNC` (the ARM7 writes
  the answer into the request line), on four lines in rotation, polled and
  sent again after half a second, three times at most
  (`gNdsAudioStorageResends`). The ARM7 storage mailbox grew from 20 to 32
  messages: the most the ARM9 can have in flight is 22 (the read and its
  resends 4, FGM fills 16, the motion prefetch 2). The ARM7 service writes a
  health line the ARM9 owns (requests taken and answered, the most queued, its
  main loop's VBlanks), shown on the report's row 14 with the resends. A resend
  fixes a dropped request; a stalled service shows in the health line.

### Third report set (owner, 2026-10-12, play-1012y)

Eight freezes over two consoles (Hyrule, Peach's Castle, Sector Z, Kongo
Jungle; Crash, Metal Mario, Mr. Game & Watch, Mad Piano, Kirby, Bowser, Roy,
Peach, Meta Knight, Ness, Snake, Dedede), a capsule one console showed as a
Poke Ball, and a "battle stall" report seen too briefly to photograph. The
same pairs in the harness (`NDS_NET_LAB_SWEEP_REPRO=4`, every item at Medium,
two-minute matches; `own1`, 40 minutes, 10 matches) froze nothing and stayed
in step: 0 desyncs, aborts, heap overflows or watchdog trips, 0 native
failures. What changed:

- **Kirby.** Two Kirby faults were real and are fixed (`docs/P4/P4_STATUS.md`,
  "The 1012y playtest"): with a content's power in a match of one or two he
  was never drawn, and with Lanky's power a landing neutral special made
  Mario's fireball from a file the match had not loaded -- a data abort, so a
  frozen console. Weapons now refuse a missing file instead of faulting.
- **The radio's receive drain is bounded.** The drain walks the MAC's receive
  buffer by each header's length word, as Calico's did; a header the MAC
  overwrote in a receive overrun (a busy channel) sends that walk anywhere,
  and a walk that never lands on the write cursor spins the radio thread --
  priority 0x12, above the storage thread (24) -- so the game thread waits on
  a read nobody serves: a battle stall, music on (the BGM thread outranks
  it). The drain now walks at most 64 frames and skips to the write cursor at
  a cursor or length outside the receive region
  (`NDS_NET_STAT_RX_RESYNC`; net ABI 2).
- **The end-of-match wait feeds the watchdog.** Waiting up to 3 s for the
  peers' terminal digest (`ndsNetBattleEnd`) did not count as progress, so a
  slow peer could draw a BATTLE STALL report over a healthy ending; it counts
  now, as the batch gate's wait does.
- **Joins survive a lost packet.** A guest sends JOIN_REQ again every 30
  frames while it waits (the host answers a known MAC again), and only a
  refusal (full, another build) skips the room for the rest of the search; no
  answer at all asks again while the room still shows. Before, one lost
  request or answer skipped the only room in range for good.
- **A guest takes the host's messages from the host's MAC** (snapshots,
  START, GO, CANCEL, the host's close), as the host already took the guests'.
  The session id rides every packet in the clear.

With these changes (`own2`, 20 minutes): 10 matches through one join and the
lobby's rematches, 0 desyncs, aborts or watchdog trips, 1 lean decline over
the run (`own1` before them: 1,629, the undrawn Kirby).

The "intermittent white horizontal line artifacts" have no emulator
counterpart: melonDS answers RDLINES_COUNT with a constant and never
underflows the 3D line buffer, which on hardware leaves lines wrong when a
scanline holds more than the engine renders in time. Each flush now reads
DISP3DCNT's two fault latches (line-buffer underflow, polygon/vertex RAM
overflow) and acknowledges them; the battle FPS row adds `L<n> R<n>` (frames
with each fault this match) once either is nonzero, so a photo during the
lines tells an overload from a drawing bug.

The freezes themselves still have no photograph: the report stays on the
lower screen while a console is stuck and is redrawn every second; a photo of
it (both consoles if both stop) names the stuck call.

### Recovery from freezes and lag (owner, 2026-10-18)

"Recovering from a freeze or lag in multiplayer is unreliable." In the
two-console harness (`NDS_NET_LAB_DROP=N`: every 1,200 batches the guest's
radio goes deaf for N VBlanks, and 600 batches later the host's;
`gNdsNetLabDropMode` 1 stops the game thread instead, so nothing drains its
receive ring) every case below N = 600 resumed in step: dropouts of 2, 5 and
9 s and freezes of 3 and 7 s, two or three one-minute matches each with
items and two level-9 CPUs, 0 desyncs, 0 aborts, 0 record conflicts,
2,000-6,100 digest compares per console. Anything longer ended the match:
a stall abandoned it after 10 s.

- **The stall bound is 30 s** (`NDS_NET_STALL_ABORT_VBLANKS`): a 15 s
  dropout now resumes (stall high-water 967 VBlanks, match completed, 0
  desyncs).
- **Anyone waiting may leave.** While the lockstep waits, "Hold START to
  leave." shows under the waiting line; holding START 2 s leaves (a guest
  as before; the host now too, which closes the room, NO CONTEST for
  everyone). Outside a stall START stays the host's pause.
- The 40 s dropout of `NDS_NET_LAB_DROP=1` checks the bound: NO CONTEST on
  both consoles, then the next match.

Hardware freezes longer than 30 s, or a console that never comes back, still
end the match; the open question for the owner is what the failed
recoveries showed (a frozen picture, "Connection lost", "Out of sync") and
for how long.

**Owner hardware, 2026-10-18 (`play-p7f`, channel 13):** the host froze 7 s
into a two-console match on Peach's Castle, its picture still, no freeze
report, its music still playing; the guest showed "Waiting for J..." with
its radio counters (receive ring full 173 times, batch 434). Music means the
ARM7 ran; no report means the ARM9 stopped where its 1 Hz watchdog (a timer
IRQ) could not run. The renderer's texture upload (`ndsRendererHardwareReplaceTextureData`
in `nds_renderer_textures_effects.c`) copied on DMA 0 with `dmaCopyWords(0, ...)`
while the geometry FIFO's transfer, also DMA 0, could still be running (the
fighter replay and the stage program leave it for the next writer to wait
on): the copy rewrote that transfer's registers mid-list, the engine waited
on a command's missing parameters, and the next CPU write to the full FIFO
stalls the ARM9 on the bus. The 10/07 report's DMA 0 that "never finished"
(148 commands queued, busy set) is the same race seen from the DMA wait.
libnds's own glTexImage2D programs DMA 0 too. The replace copies on DMA 3 now, and the glTexImage2D / glColorTableEXT wraps wait for the FIFO
transfer first (`02f17b20f59`); a hardware retest decides. Channel 13 stays (owner, 2026-10-18).

## Testing

- `melonDS-mp`: the owner's melonDS-Accurate `master` (the build the runner
  slots use) plus `scripts/tools/linkclock/melonds-linkclock.patch`.
  `MELONDS_MP_INSTANCES=N` opens N in-process instances of the ROM, which share
  emulated wifi and, since 2026-12-23, one clock. Before that each ran as fast as
  the PC let it, so a stutter of the PC was a wait of seconds in the game: waits
  and lost connections of older runs say nothing about the game (the digests do).
  `MELONDS_NO_ACTIVATE=1` keeps every window minimized and never activated.
- Lab builds: `NDS_NET_LAB_PING=1` (radio exchange at boot),
  `NDS_NET_LAB_MATCH=1` (two consoles agree a fixed match at boot), and
  `NDS_NET_LAB_LOBBY=1` (an autopilot drives the real menus through host,
  join, pick, stage, match, Results and rematch). `NDS_NET_LAB_INPUT=1`
  scripts each console's battle pad. With the autopilot, `NDS_NET_LAB_DROP=1`
  mutes the guest's radio for 15 s in the first match, and
  `NDS_NET_LAB_SWEEP=1` runs ten matches whose descriptor the host fills in:
  the nine VS stages in turn, two level-9 CPUs (Kirby among them), every item
  at the highest rate, one-minute time matches. With the sweep,
  `NDS_NET_LAB_TEAMS=1` cycles the matches through four Team Battle layouts
  (each human with a CPU partner, team attack off; the same in four-stock
  Stock with team attack on, where the guest's scripted START steals; three
  teams; both humans against the CPUs) and a free-for-all, and
  `NDS_NET_LAB_LEAVE=N` makes the guest hold START (Leave) in its Nth battle.
  `NDS_NET_LAB_SWEEP_REPRO=N` replays a reported setup instead of the sweep
  (2: Donkey Kong host against Luigi guest, each VS stage in turn, every
  item at Very High; 3: four heavy P4 mixes with two CPUs on Hyrule and
  Sector Z; 4: the owner's play-1012y pairs on their stages, every item at
  Medium), and `NDS_NET_LAB_HANG=1|2` freezes the guest at batch
  600 for the freeze report.
  `NDS_NET_LAB_SOAK=1` (with the sweep) plays rooms without end: the two
  consoles swap host and guest every room (host rotation), and the rooms cycle
  through a lobby-only visit (join, pick, the host closes), one match, a match
  and a rematch, and one where the guest leaves mid-match; the host closes
  every room by holding B. Every VS Mode entry samples the libc heap
  (`gNdsNetSoakHeapFirst/Last/Max`), so a per-room leak shows as growth, and
  each batch's net digest is kept after each of its parts (replay digest,
  battle state, stage, items, weapons: `gNdsNetLabParts`), so a mismatch
  names the first part that differs.
- Gate ROM: `NDS_NET_LAB_GATE_RADIO=1` compiles `gNdsNetLabGateRadio`; set
  to 1 at boot (`sample-tick-hud-buckets.ps1 -BootSetGlobals`), the
  four-fighter gate battle opens a room and runs the lockstep with the console
  as its only human, so the same ROM measures the gate with and without the
  radio.

## Evidence (2026-10-06, melonDS-mp, lab autopilot)

| Run | Consoles | Result |
| --- | --- | --- |
| `ping1` | 2 | 600 sent each; every packet of the 380-frame overlap received, 0 gaps, 0 TX errors |
| `match1` | 2 | Fixed match from boot: 2,124 batch digests compared, 0 desyncs; identical Results (Mario wins, KOs 2/0, TKO 7/8) |
| `lobby1`/`lobby2` | 2 | Title to battle through the real menus in 9-20 s: 1 join, 1 start, 0 desyncs; identical Results (DK wins); both back in the lobby |
| `lobby4` | 4 | 3 joins, human mask 0xF, ports 0-3; 784-1,432 digest compares per console across 3 peers, 0 desyncs, 0 bad packets; all four back in the lobby after Results |
| `drop3` | 2 | Guest radio muted 15 s mid-match: both end it as NO CONTEST, meet in the lobby, and play the next matches (3 matches, 3 starts, 0 start failures) |
| `sweep1` | 2 | 8 rematches, 2 humans, items off: 17,041 / 17,114 digest compares, 0 desyncs, 0 aborts, 0 record conflicts |
| `sweep2` | 2 | 9 matches in 12.7 min: all nine VS stages in turn, 2 humans + 2 level-9 CPUs (Kirby in two), every item at Very High, 1-minute time: 19,486 / 19,536 digest compares, 0 desyncs, 0 aborts, 0 record conflicts, 0 bad packets, 9 starts / 0 failures; mid-match captures show identical damage on both consoles |
| `css2` | 2 | Real-time lobby captures: 1P/2P tokens, panel tags and both cursors on both consoles; the guest's costume press reaches the host (DK costume 1 in both previews and both descriptors); PRESS START only on the host; the guest watches the host's stage-select cursor |

## Evidence (2026-10-07, team audit)

| Run | Consoles | Result |
| --- | --- | --- |
| `teams1` | 2 | 10 matches, every item at Very High: 7 Team Battle (each human with a CPU partner, team attack off; both humans against the CPUs in Stock with team attack on; three teams) and 3 FFA (one sudden death): 19,077 digest compares, 0 desyncs, 0 aborts, 10 starts / 0 failures. The guest's battle state matches the descriptor in every match (teams, colours 0/1/3/CP 4, team costumes); identical team Results on both consoles ("GREEN WINS!") |
| `repro1` | 2 | The owner's failing setup in the harness (Kirby against Yoshi on Hyrule, two humans, two-minute time, every item at Medium) with the scripted pad widened to every mapped control (grab, shield, taunt, all specials): 8 matches, 26,285 digest compares, 0 desyncs, 0 conflicts, 0 bad packets -- the game stays in step; the hardware failure was the radio driver (above) |
| `radio1` | 2 | Calico's drain replaced, the native VS START host/join: host chose HOST and the guest JOIN, the lobby and two matches ran, 4,431-4,495 digest compares, 0 desyncs; each radio about 5,050 frames sent and 5,000-5,100 received, 0 ring-full, 0 TX buffer stalls |
| `gate-radio` | 1 | Plan section 12, P3-0C: the official four-fighter gate ROM built with `NDS_NET_LAB_GATE_RADIO`, measured with the switch off and on (on: the battle opens a room and runs the lockstep as a one-human net match, so every batch pumps the radio, sends its INPUT packet and folds the net digest; 1,961 batches). WORK-H P50 744,576 -> 767,488, P95 1,050,048 -> 1,068,672, two-VBlank share 96.8% -> 96.0%, replay digest identical over all 1,960 frames: the gate stays green with the radio running (`artifacts/performance/2026-10-07_p3-gate-radio`, local) |
| `soak1`/`soak2` | 2 | `NDS_NET_LAB_SOAK` with the play-1007d digest: the rooms after a guest's Leave desynced -- Jungle at batch 297, Hyrule and Yoshi's Island at batches 0-1 -- while both consoles' setup heap size and use were identical (traced on both): the digest read bytes that depend on each console's history (the stage state union, the weapon pool's `lifetime`), which a Leave makes differ (the two consoles' last match ends on different ticks) |
| `soak4` | 2 | The same soak with the stage union cleared per scene and weapon `lifetime` out of the digest: 19 rooms and 20 matches in 25 minutes, the roles swapped every room, lobby-only rooms, rematches and four guest Leaves: 30,051 digest compares, 0 desyncs, aborts only the four Leaves; libc heap at each VS Mode entry 1,027,176 B first and 1,042,736-1,044,032 B after (no growth) |
| `race` | 2 | The owner's start race, reproduced: the guest's radio deaf for 6 s as it accepts START (lab `NDS_NET_LAB_STARTLOSS`; first by a gdb write) -- before the fix the host gave up after 3 s and went back to the lobby (1 start failure) while the guest entered the battle alone and aborted ("Connection lost", NO CONTEST). After it: a 6 s dropout withdraws the round on both consoles (host 1 failure, guest 1 cancel, nobody in battle), a 3 s dropout still starts the match from the late ACKs; then 2-3 matches, 0 aborts, 0 desyncs. A 5.5-minute soak without loss: 5 matches, 0 failures or cancels, 0 desyncs, the one abort the scheduled Leave |
| `soak5` | 2 | The same soak for 2 h 15 min: 107 rooms (each console host 53-54 times) and 110 matches over all nine VS stages, 26 guest Leaves: about 162,000 digest compares per console, 0 desyncs, aborts only the Leaves; setup heap identical on both consoles every room; libc heap at each VS Mode entry 1,027,176 B first and 1,042,464-1,045,200 B after (flat over two hours) |
| `teams2` | 2 | Same sweep with the second layout set (the four-stock Stock match pairs the guest with a CPU) and the terminal-digest check: 10 matches plus 2 sudden deaths (one in a Team Battle), 20,719 digest compares, 0 desyncs; the guest took its CPU partner's stock 5 times over the link (`ifCommonPlayerStockStealMakeInterface`, thief 1); in the tenth match the guest held START: it left, the host ended the match as NO CONTEST (1 abort), dropped it from the room (human mask 0x1) and returned to the lobby |
| `frzr` | 2 | Freeze report: the guest's game thread blocked at batch 600 (`NDS_NET_LAB_HANG=2`, DK against Luigi on Dream Land). The host waited 10 s, ended the match ("Connection lost", 1 abort) and went back to the lobby; the guest's lower screen showed the report 3-4 s after its last frame: game thread waiting (status 3), first stacked return `ndsNetBattleGate` (the blocked call), then `ndsR2HostBattlePresent`, `ndsR2BattleRun`, `syTaskmanRunTask`; BGM SEQ 0x68E then 0xA1C a few seconds later (the ARM7 still streaming), RX ring overflows climbing (nobody drained the frozen console's ring). Breakpoints on the trip marker and the renderer confirmed one trip and a redraw each second |
| `frz3` | 2 | The owner's freeze setup in the harness after the music changes (`NDS_NET_LAB_SWEEP_REPRO=2`: DK against Luigi, every VS stage in turn, items at Very High, scripted pads), 24 minutes with window captures every 2 minutes: 10 matches on each console, 0 aborts, 0 desyncs, 0 BGM error stops, 0 heap overflows; the guest's longest lockstep wait 10 VBlanks. No freeze reproduced in the emulator: the hardware retest with the freeze report (play-1007g) is the evidence still owed |

## Evidence (2026-12-23, two linked consoles on one clock)

Matches with two humans on scripted pads, two level-9 CPUs and every item at the
highest rate; "heavy" is `NDS_NET_LAB_SWEEP_REPRO=3`, five minutes each. Waits are
those of one console in one match behind its first ticks, a late picture is one
shown for a refresh more than planned. 0 desyncs, 0 lost connections in all of them.

| Run | What | Result |
| --- | --- | --- |
| before | delay 2 ticks, each packet once, not in step | the console that loaded first waited at up to 4,049 of 4,086 gates, 7 ms each |
| `h1` | the same, in step | 3 matches: 0 and 10 waits, 59.5-59.7 FPS |
| `e1` | `h1`, one console mute for a second at every match's end | 3 matches, all of them finished with a result (NO CONTEST before) |
| `r2` | heavy, delay 2 | 2 matches: 0 and 10 waits, 59.8-59.9 FPS, 1 to 14 late pictures of 18,486 |
| `r1` | heavy, delay 1 | 2 matches: 0 to 32 waits, 59.9 FPS, 0 to 4 late pictures |
| `k1` | delay from 1 tick, each packet twice | 3 matches: 1 to 15 waits of about 2 ms, 59.5-59.8 FPS, 0 to 3 late pictures of 4,086 |
| `k2` | `k1` with 3% of the packets lost | 3 matches: 1 to 27 waits, 59.5-59.7 FPS, 0 to 2 late pictures |
| `k3` | `k1` with 10% lost | 3 matches: 30 to 70 waits, 59.5-59.7 FPS, 0 to 1 late pictures; the delay stays at one tick |
| `sd5` | real pads scripted, one console with a slow card (1 ms to begin a read, 0.25 ms a sector) | 2 matches: 0 to 236 waits, 59.5-59.7 FPS, 0 to 5 late pictures |
| `q3` | four consoles, four humans on scripted pads | 2 matches and a sudden death: 2 to 25 waits, 59.5-59.7 FPS, 0 to 1 late pictures |
| `f3` | `k1` with the lower screen's picture | 59.6-59.8 FPS, 1 and 2 waits |
| `late1` | the guest comes up 14 s after the host, whose match runs | waits it out, then two matches together, 0 to 62 waits, 59.4-59.8 FPS |
| `q6` | four consoles, 3% of the packets lost | 3 matches and a sudden death: 0 to 129 waits, 59.5-59.7 FPS |
| `late-join` | with the debugger, a third player without a fighter comes in 15 tics before the host's start is over | withdrawn one tic later; then the match of the two others, to its end |
| `late-back` | the same with a guest who puts the fighter back | the same |

## Evidence (2026-12-24, consoles with different cards)

A battle's heap is what libc has left as the game starts, and the map of where the
ROM's pieces lie on the card is a malloc before that, 12 bytes a piece. These runs
make such a malloc at its place (with the debugger, in `__wrap_nitroromGetSelf`), on
`c04e8fc8c63`: two humans on scripted pads, two level-9 CPUs, items at the highest
rate. Each is a match on Sector Z, then a second one in the same room, both with a
sudden death: 4,672 ticks and 2,339 digest compares. The heap had the agreed size in
every battle. 0 desyncs, 0 aborts, and the same random seed at each battle's end in
all of the two-console runs.

| Less memory on | Taken | Agreed size | Before (`180db009552`) |
| --- | --- | --- | --- |
| the guest | 512 B | 0xcdc00 | "The consoles' setups differ" at the first digest |
| the guest | 50 KB | 0xc1600 | the same |
| the guest | 70 KB | 0xbc600 | the same |
| the host | 3 KB | 0xcd200 | not run |
| the host | 70 KB | 0xbc600 | not run |
| all four consoles | 512 B, 3 KB, 50 KB and 70 KB | 0xbc600 | not run; now 3,304 ticks, 4,965 compares a console |

The guest with 3 KB less played two other matches, also with their sudden deaths:
3,161 ticks, 1,584 compares, 0 desyncs (before: the setups differ). With the heap
moved by 3 to 70 KB every word of the fighters, their joints, items and weapons was
the same in the three ticks compared of each first match (up to 7,567 words a tick),
pointers and handles aside.

## Evidence (2026-12-24, consoles with different pasts)

Two linked consoles need not have lived the same: one may be in its first match and the
other in its tenth, after other modes, with another card, other settings and another
picture rate. In these runs the debugger leads each console through a past of its own to
the lobby, where they link: two humans on scripted pads, two level-9 CPUs, items mostly at
the highest rate, 1,386 to 2,886 ticks a match. Besides the digests every word of the
fighters, their joints, items, weapons and the ground was compared in some ticks of most
matches, 6,500 to 9,500 words a tick.

61 matches and 36 sudden deaths, 156,506 ticks and 78,340 digest compares, with all twelve
original and all 19 added fighters: 0 desyncs, 0 aborts. A is `c04e8fc8c63`, B
`b0f58d0e47f`, C `2108ae1257f`. "Heap 3 KB on" is another card on one console.

| Past and difference | Then linked | ROM | Matches | Ticks | Compares |
| --- | --- | --- | --- | --- | --- |
| five matches on one console, none on the other | all 19 added fighters | A | 5 + 3 | 13,711 | 6,862 |
| the same, heap 3 KB on | Kirby and the powers of 15 added fighters | A | 5 + 1 | 11,916 | 5,964 |
| all joints of one console on one slot of the hit code's table | nine added and seven original fighters | A | 4 + 3 | 12,103 | 6,057 |
| the five matches again, every allocation logged | Falco to Peach (eight) | B | 2 + 2 | 6,568 | 3,287 |
| one match and two, heaps 50 KB apart | mixed, Kirby's powers | B | 2 + 2 | 6,856 | 3,432 |
| two matches on one, heap 3 KB on | four Palutenas; Kirby with her power | B | 3 + 1 | 7,415 | 3,711 |
| one match on one, heap 50 KB on | the same, 37 ledges caught | B | 3 + 1 | 7,424 | 3,716 |
| 60 pictures a second against 30, heap 3 KB on | seven original and nine added fighters | B | 4 | 8,544 | 4,276 |
| three and two matches, heap 3 KB on | Kirby and the powers of the eleven other original and of four added fighters | C | 6 + 3 | 15,744 | 7,880 |
| one console: a team match with handicaps, mono sound, a slow card (a read is done only in a quarter of each picture's time); both: 3 % of the packets lost; heaps 50 KB apart | eight fighters, handicap on and automatic | C | 3 + 2 | 7,019 | 3,514 |
| one console's heap full of 0xA5A5A5A5 before each battle's load | 15 added fighters, Kirby with the powers of nine | C | 6 + 5 | 15,288 | 7,654 |
| 1P stage and Break the Targets on one; Training, a match, Board the Platforms on the other | Bowser, Sonic, Kirby, Palutena; Wolf, Snake, Ike, Peach | C | 2 + 2 | 5,635 | 2,821 |
| the same five matches on one, heap 3 KB on | the four added stages and the small Yoshi's Island, all twelve original and eight added fighters | C | 5 + 5 | 12,037 | 6,027 |
| none, heap 3 KB on | four Palutenas at 120 %, 11 ledges by the slow clips | C | 1 | 2,886 | 1,444 |
| none, heaps 50 KB apart | all 19 added fighters, 49 ledges | C | 5 + 2 | 11,325 | 5,669 |
| as the row with the slow card | automatic handicap, then two team matches | C | 3 + 2 | 6,633 | 3,321 |
| two matches left by pause on one, heap 3 KB on | Meta Knight, Mr. Game & Watch, Link, Ness; Kirby, Bowser, Sonic, Palutena | C | 2 + 2 | 5,402 | 2,705 |

**Found and mended.** The hit code's table of joint worlds went by addresses, and a picture
wrote into it as well (`3a3a584f0cc`, `897a3c12919`); no match was seen to part by it. The
read-ahead of motion clips took a page from the battle's heap in idle time, for what an
earlier match had taught it: after a match with Ike one console's heap lay 0x220 bytes
further on from tick 482 of a match without him (`58f1b3954b7`); no tick went by that
either. As a counter-test the runs found the fault that `5b5704a4f3d` mends in a ROM from
before it: Kirby's copied tornado, tick 580.

After the runs, two sums of a file and the address of a name (`ftcommonattacks4.c:125`,
`itdogas.c:304`): the name is a variable here, so Ness's bat looked for its reflector, and
Koffing's smog for its size, at an address outside the RAM that differs between consoles with
different cards. No run parted by it; what a DS reads there is not known. Both take the offset
now, and `scripts/fighters/test_file_offsets.py` finds such a sum.

Three more linked matches and a sudden death with the mend (`8e670ebf4df`), two Nesses who
swing at Mario's fireballs and Fox's lasers while a ball with Koffing in it falls beside
them every 150 ticks: 7,955 ticks, 3,981 compares, 0 desyncs, 48 shots sent back, each in
the same tick on both. The digest does not see how large a smog's hit area is, so its
size, scale and place and the offset of its attributes were compared word for word, every
cloud in every tick: 24,704, all the same, in the third match with one console held at 30
pictures a second.

**Sudden Death's letters** (`77fe4d908e3`), with one console's heap cut to 57,024 free bytes
as the match goes over into it: A ends at its first digest, "The consoles' setups differ";
B plays its 754 ticks to the end, whichever console it is.

**What differs without harm:** where the magnifying glass is drawn, the unused half of the
turn's button mask, and fields of new objects that nobody sets or reads.

**Only the debugger gets there:** with the screen flash off (`is_allow_screenflash`, which no
menu switches) a console makes one object less and the match ends at its first digest; and in
the lab ROM the sweep applies its match after the handicaps are in the START packet, so a
match without handicap parts after one with automatic handicap. The stage select applies it
first.

**Not covered:** real consoles; three and four consoles with different pasts; hours of play
before the match; a slow card with every fighter and stage.

## Open

- Hardware validation: an original DS and a DS Lite play through (owner,
  play-1007c). Four physical consoles, host rotation and a long soak on
  hardware are the rest of the release set (plan section 12).
- The arena still starts where each console's libc leaves off (plan 7.2 item 4);
  only its size is agreed. No result of a tick goes by an address: the one table
  that could have made it so, the hit code's joint worlds, takes its slots by the
  number of the joint's `FTParts` record (`scripts/fighters/test_joint_cache.py`).
- Two linked consoles may have different amounts of the heap left: drawing takes a
  fighter's spare list from it (`ndsFtrLeanSpareTake`, 17,680 B), at another tick on
  a console that leaves out a picture. Two limits in the tick look at what is left,
  25 KB for new GObjs (`ifCommonSetMaxNumGObj`) and 8 KB for effects
  (`gcMakeGObjSPAfter`). They stay as they are: the least that a measured match had
  left was 108 KB (Ike, Palutena, Fox and Mario on Sector Z).
- A battle's first picture has to stand behind the same number of ticks on every console.
  Its draw can take the stage's program from the battle's heap (`ndsStageGxAllocBody`,
  8,848 to 16,824 B in the runs), and the first digest holds what is taken behind the
  second tick. With one console held at 30 pictures and the other at 60 (`gNdsBattlePace`,
  a switch of the lab) one has drawn by then and the other has not: "The consoles' setups
  differ", 3 of 3. The automatic pace does not get there. A battle is made ready in 3 to
  14 refreshes after its pacing starts, so its first picture has none of its own left and
  gets a second tick, on both consoles in all of 20 linked battles, also with two fighters
  only, with a slow card on one console and 3 % of the packets lost, and in a sudden
  death. The next version makes that a rule: two ticks, whatever the pace.
- Reproducible builds, so players who build the same commit from their own
  N64 ROM get the same build identity. The binary holds no repository path,
  but libnds's inline asserts embedded the devkitPro install path
  (`C:/devkitPro/libnds/include/nds/arm9/sprite.h`, `background.h`,
  `videoGL.h`), so a toolchain installed elsewhere gave another identity: the
  compiler now maps that prefix to `devkitPro` (`-ffile-prefix-map`). A
  second build of the same commit on another machine is still to be
  compared.
- Perturbation runs (plan 7.4) on hardware: other cards, menu histories, a poisoned
  heap and a slow card are done on the emulator (above).
- The net digest folds no AI state (plan 7.3 adds it only if a divergence
  ever escapes the current fields).
- The lifecycle soak ran 2 h 15 min and 107 rooms in the harness (`soak5`,
  above); the same soak on hardware is part of the release set.
