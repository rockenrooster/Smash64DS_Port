# P2-6 — Natural Campaign Integration and Qualification

1P is active under the owner's September 10 unpause. Imported scenes, driver, variants, native exports, stage packets and host tests already exist in varying states. This plan turns those pieces into a complete playable campaign; it does not call them absent or automatically accepted.

## Authoritative seams and existing work

The source `sc1pmanager` owns the persistent run, sequencing, allies, continues and progression. `sc1pgame` owns source battle setup, waves and score events. `sc1pstageclear` owns the tally; `sc1pbonusstage` owns Bonus 1/2 integration. DS bridges replace platform entry, resources/rendering and hardware services, not campaign meaning.

Reuse `battleship_sc1pmanager.c`, `battleship_sc1pgame_runtime.c`, the imported menu/intro/tally/continue/bonus/tail scenes, variant/Boss exports and existing actual-C/host tests. The reviewed runtime bridge still contains explicit Boss/Polygon refusal paths; an export existing is not proof that the caller admits it. Resolve guards against the actual needed native/assets/behavior capabilities, never blindly remove every guard or infer readiness from the flag.

`NDS_P2_1P_GAME=0` in a published configuration is not a pause or a claim that code is missing. Flag-on candidate work must preserve the VS configuration and be qualified before publishing an enabled feature.

## Campaign walk status (2026-10-01)

The walk ROM (`TARGET=smash64ds NDS_P2_MENU_WALK=1`, route 1: the human a
level-9 CPU, enemies level 1, enemies below stage 12 KO'd every 45 frames)
plays the whole ladder: stages 0-13, every bonus, Master Hand, Ending, Staffroll
and Congra (walks `cwalk29`..`cwalk48`, `artifacts/visibility/2026-10-01_1p/`).

| Stage / scene | Native failures | State |
|---|---|---|
| 0-3, 5, 9 | 0 | clear (full walk `cwalk45`) |
| 4 Mario Bros | 0 (was 45 sprite) | the ally's heart tag: its sprite row was missing from the IFCommonPlayerTags geometry table, and the OAM arm refused tag 5 |
| 6 Giant DK | 0 | a DK player/ally loads DK's full files here (the compact pack faulted Giant DK's construction) |
| 8 Kirby Team | 0 | |
| 10 Meta Crystal | 0 | the Mario/Luigi/Metal Mario pipe: the deferred-desc retry now names the entering fighter's Special2 slot first (a Mario ally or Metal Mario after Mario Bros faulted on a bare effect GObj) |
| 11 Race | 0 | the lights drew opaque: a Sec layer's display head 1 enters with G_RM_AA_ZB_XLU_SURF (layer 1) or G_RM_AA_XLU_SURF, and the stage generator had seeded it as zero; head 1 now starts translucent (`head_entry_othermode_l`, runtime `ndsNativeStageHeadEntryOtherModeL`) and its runs request intensity coverage for their I8 BLENDPE lerp. Same fix on Sector Z's glows and the alpha-threshold head-1 runs of the boards, Hyrule, Zebes, Saffron and Mushroom Kingdom |
| 12 Polygon Team | 0 | low-water 91,540 B (fighter files in the overlay tail) |
| 13 Master Hand | 0 | stood frozen (owner 10-01): the port's entry statuses lacked the source's Boss arms (Appear -> his own Wait, his AI target), and his 30 battle motions were stub symbols with no file. They ride the 1P rows now, his 8 AnimJoint motions flagged AObj32 so their scripts are normalized (as AObj16 his Appear never ended and he stayed an undamageable ghost). `mh05`: attacks cycle, Link damages him |
| 7 Board the Platforms | 0 | the platforms' lit lists are baked with the bonus2 maps' light (20, 45) between a G_LIGHTING clear/restore, so the executor no longer lights each vertex every frame (same image, `lit03`). The platform lights (DObjs 1-2, DL link 1) drew opaque: the source's layer-1 head 1 starts them at G_RM_AA_ZB_XLU_SURF and their BLENDPE lerp's alpha is TEXEL0 * PRIM on an I8 tile; the baked roots now carry each head's render mode and request intensity coverage (owner: "they look good now") |
| Board maps, Race, Meta Crystal, Small Dream Land | 0 | the map structures drew in false colour (owner 10-01: "map structure colors"): every battle's pre-render function sets G_LIGHTING and aims light 1 from the map header's light_angle, and these lists never clear it, so their vertex colour bytes are normals. The stage generator folds the RSP's lighting into those colours (`bake_source_lighting`: ambient + diffuse * max(0, N.L), the light in the binding's frame, the lists' own gSPLightColor words; 27 packets). `lit01`: Link's boards draw their sandstone brick |
| Ending 48 | 0 stage | the room draws: each room GObj submits its own tree with the room camera and the MVCommon lists run as baked roots (`generate_nds_native_item_baked.py` GOBJ_SCENE). The table is a NitroFS file the ending loads into its own heap (`movies/room_baked.bin`, 22 KB; linked into the overlay tail it had cost every scene's arena 22 KB). The props' later lists inherit TLUT mode, texture and flat unlit geometry from the list before them (seed replay); the background's lit lists are baked with the room light (45, 45); walls past the v16 range store their vertices shifted (`vertex_shift`, up to 7,658 source units); the books' CI8 cover indexes one colour past its 255-entry TLUT (load widened to 256). The fade-in and closing light drive MASTER_BRIGHT (`ndsVideoSetSceneFade`); the figure draws through the intro's transient fighter submit (`end11`); 1 sprite failure a frame remains |
| Staffroll 56 | ~1 sprite/frame | names and jobs draw natively (glyph quads, `cwalk53`); crosshair and box via the S2D tenant, frame rects in the overlay |
| Congra 55 | 0 | correct |

**10-04 all-fighter sweep** (walk-all6 = r77 content; scratchpad `cwall.ps1`, Congra
kills by `congrawatch.ps1`): Luigi, Mario, DK, Link, Samus, Captain Falcon, Ness, Kirby,
Pikachu, Jigglypuff and Fox play stages 0-13, Ending, Staffroll and Congra with 0 native
failures and heap low-water 54,180-67,212, except Fox's Sector Z stage: 12 frames of an
off-screen dust puff declining at the near plane beside the 1P camera (`6c14ffb250d`,
BUG_NOTES V1; walk-all7 Fox: 0 failures, 72 clipped triangles). Yoshi loses Master Hand
to the level-9 walk CPU on every try (0 failures across six fights); his Ending and
Staffroll were walked with MH's damage poked to 299 (`yoshiend.ps1`, 0 failures,
`artifacts/visibility/2026-10-04_endings/yend01`).
| Bonus boards, every fighter (owner playtest 10-01, Kirby) | 0 | 15 of the 24 boards drew no map, only targets and platforms (the walk ran Link only). Their first brick is a CI4 image using index 3 under a three-colour LOADTLUT (the other nine load four colours of the same image); the RDP reads stale TMEM there, the DS resolve refused the texture (BAD_TLUT) and the stage owner refused the whole map every frame. A stage palette shorter than its indices now reads the source's following palette words (`98be04a7540`); `bonsweep.ps1`: all 24 boards load their GX program |
| 12 Polygon Team as Kirby (owner playtest 10-01) | 0 | froze two thirds in: in a match a copy hat binds only from the set admitted at its start, and the Polygon Team admitted none, so the first swallowed polygon reached `ndsKirbyHatResidencyHalt(5)`, an infinite loop. A power outside the set now loads late into the slot's working buffer above the 25,600-byte floor; failing that the hat does not draw and the power stays (`1c1c67b90f4`; forced-empty test: 2 late loads, no freeze) |

Battle HUD anchored to the 3D (owner 10-01: tags "offset around edges of
screen", VS too): fighter tags, item arrows and hit sparks map a projected
point with the battle 3D's own scale -- the camera's 300 x 220 viewport fills
256 x 192, so x 128/150 and y 96/110 -- instead of the 2D layer's uniform 0.8,
which pulled them toward the centre by up to ~8 px at the edges
(`ndsIFCommonBattleScreenX/Y`).

The 1P venues (team stages, Metal, Polygon, Final Destination, the Race and
both boards per fighter) now take the VS stages' compiled GX templates
(`compile_nds_stage_gx.py`, `sNdsStageGxPaths`); the boards' bodies may run to
48 KiB (Purin's Board the Platforms is 46,552 B).

Per-battle pacing in the walk (present intervals of 2 VBlanks, `PACE`;
proxy, not the gate): 0 93%, 1 Yoshi Team 78%, 2 94%, 3 93%, 4 86%, 5 93%,
6 94%, 7 Board the Platforms 18%, 8 96%, 9 94%, 10 95%, 11 Race 72%,
12 Polygon Team 39%, 13 Master Hand 89% (`cwalk54`). The walk KOs an enemy
every 45 frames, so the team stages spawn far more often than in play.
Board the Platforms was 6% (`cwalk49`): its ARM9 profile
(`artifacts/task37-census/1p-pf01-st7`) put 177 of 200 frames over the gate,
led by the platforms' per-DObj submit (`ndsRendererAdapterSubmitStageDLBody`,
275K cycles/frame). Their baked roots now take the stage DL fast lane
(`NDS_SDL_ROUTE_BAKED`): 833M -> 653M cycles over the same 200 frames
(`1p-pf02-st7`), now led by the baked emit (205K cycles/frame), the native
stage segments (188K) and texture binding (118K).

Owner floor for content work (10-01): WORK P50 under 1.12M ticks, i.e. more
than half the frames within two VBlanks (`PACE` b2). The Polygon Team's
packets never replayed -- each polygon needs 28 texgen groups and 484 texgen
sites against the packet struct's 8 and 256, so every draw recorded, faulted
and drew direct; a record now takes the overflow from the top of its own
region (`04cc889b6e4`, with the texgen divides as reciprocals and 1P stage
runs culled by their bounds). Polygon Team 22% -> 58% (Link), 48% (Kirby);
Race 9% (b3 79%); Board the Platforms 20% (Kirby, idle). The lean path for
the 1P-only owners was tried and reverted (polygons re-materialized every
frame, +700K cycles).

10-01/02 floor work (natural play, 600 presented frames, share within two
VBlanks): baked roots off screen draw nothing (`1c7d84cae67`, Board the
Platforms 20% -> 84%); the texgen patch reuses directions and searches
newest first (`bb74a45cd2f`), then drops the cache scan for a previous-normal
memo with 32-bit dots (`eabbe73e0d4`: a polygon's sites are 93% distinct);
item baked roots, the GBumper quad and two-way route slots keep the Race's
lists on the stage DL fast lane (`e4f359048bb`, `eabbe73e0d4`: body submits
2,402 -> 3); an off-screen bumper quad skips its owner (`9f11dd99405`).
Polygon Team 61% -> 80%; Race 15% -> 36%. Sweep of every other stage at the
same build: 84-98% (Giant DK 84%, Master Hand 87%, Mario Bros 85%). The Race
is the one stage under the floor: three polygons, the player and Bob-ombs on
the largest map (busy median 2.45M cycles a present against 2.23M; profile
`1p-pf12r-st11`). Fighter packets then moved texgen to the geometry engine
(TEXIMAGE_PARAM mode 2 with a per-group texture matrix, `87760f7dfdf`):
Polygon Team 88%, Race 43% (median 2.28M, `1p-pf15r-st11`). Measured and
dropped as no gain: a line- or segment-level x reject in the floor/ceiling
sweeps (the y test already leaves only the lines near the fighter) and a
pointer memo for the collision geometry check (slower: cold statics). The
Race's remaining cost is spread thin: soft-float adds 143K a frame across
dozens of callers, wall/floor/ceiling sweeps 210K, poses 120K, items (six
Bob-ombs against four fighters) ~85K. Run-ahead would absorb it and is
refused (D4). What did move it: every blob-resident stage but Yoster shipped
rigid binding mask 0, so the Race composed its 24 bindings on the CPU every
frame although none moves (a frame-to-frame world probe over a 600-frame run
and a walk down the course). bonus3's mask now pins its 18 non-billboard
bindings, the compiled GX program bakes their worlds (body 39,076 B, the
boards' ceiling), and the run cull tests a rigid run's world box against one
camera x projection a frame (`56a77844b42`): Race 43% -> 50.2%, at the
floor. The other 1P-only maps followed from the same probe over a 900-frame
natural run (`1acbbf5bcdf`: Final Destination 0x17, the Polygon Team's 0x1,
Metal Mario's 0xF, the small Yoshi's Island 0x1C014); all four programs still
load, and the share within two VBlanks reads 82%, 87%, 97% and 93%. The VS
venues still ship mask 0 and need their VS heap checked before a pin: Hyrule
grows past its ceiling (30,252 -> 40,492 B), Saffron to 46,172 B, and Congo
Jungle's program already declines at runtime on the loader heap (reason 3).

### Final P95 pass (from 2026-10-02)

The gate is >= 95% of presents within two VBlanks on every 1P stage. Natural
play (walk ROM with `gNdsCampaignWalkMeasure`: the human a level-9 CPU,
enemies at source levels), up to 1,200 presented frames, stopped at the
battle's end (scratchpad `pace3.ps1`, `pacesweep.ps1`; two runs where the
stage was reached two ways):

| Stage | Within 2 VBlanks | Where the tail is (`1p-pf21s<N>` profiles, `cf95.py` P95 drops) |
|---|---|---|
| 0 Link, 2 Fox, 3 Targets, 5 Pikachu, 9 Samus, 10 Metal | 97-99% | pass |
| 13 Master Hand | 84.5% -> 94.4% | his packets faulted on capacity every frame (7,609 words, half region 4,420); now replay (`5ce05818f39`). Left: hurtbox kernel (MH's many hurtboxes), FD stage GX |
| 8 Kirby Team | 94.4% | stage GX draw, lean compose |
| 7 Board the Platforms | 87.9% -> 91.3% | baked-run texture memo thrash, now two-way (`e30b6e3747c`); a 15-frame spike from the platforms' material/anim keyframes remains |
| 1 Yoshi Team | 84-91% | lean compose, soft float, stage segments |
| 6 Giant DK | 84-89% | broad: lean compose, stage GX, soft float, pose; one 2.7M-tick texture frame at entry |
| 12 Polygon Team | 88% | hurtbox kernel, packet replays and texgen |
| 4 Mario Bros | 81-86% | four fighters (not yet profiled) |
| 11 Race | 40-52% -> 47-54% -> 58% | sweeps reject by per-line spans (`3543009dcac`); off-screen barrels and bumpers skip their draw (`9f184038139`, 47.7% -> 58.2% same ROM); left broad: items (barrel bombs' collision, hit searches), soft float |

The Race's share sits on its median, so it moves several points between
builds from layout alone; read it from same-ROM A/Bs. Master Hand's stage
background (~24 boss wallpaper GObjs) now animates through the fixed-point
cubic (`ndsGcPlayAnimAllFixedCubic`), which took its float player off the top
of that battle's soft-float callers.

### Owner r67 playtest (2026-10-02, full 1P run as Kirby)

| Report | Cause | State |
|---|---|---|
| Kirby's Board the Platforms: no moving platforms, unfinishable | two rail scripts share one SYInterpDesc; the event32 ledger refused the second (reason 13) and `gcAddAnimAll` installs nothing when one entry is refused | fixed `67670e1dacb` (shared descriptor admitted while its word still reads fixed) |
| Title freezes when idle | the idle hand-off goes to How to Play, whose ground map (0x10b) is not staged: data abort | idle title stays up (`969363d8a1e`, `gNdsMenuTitleAttract` 0); How to Play, the Characters demo arm and the auto demo are not brought up |
| 1P CSS "Option" under a blue line | the bake drew the separator fill after the labels (source fills first) | fixed `69860dc9f75` |
| Bonus 1/2 Practice do nothing | the bonus select preloaded all 12 fighters (heap halt at the 4th); now the 1P select's one-preview boundary and the preview packs; the stage runs | select's 2D draws through the S2D tenant but its portraits exceed bank E (64 KB): garbled until it gets a baked surface like the 1P select |
| Training Mode | owner: may be closed for now | its confirm plays the denied sound |
| Team stock icons (Yoshi colours, Polygon characters) | the lower HUD drew every icon in the first enemy's palette / the base fighter's glyph | each icon in its member's colour; the Polygon row is the source's single polygon icon |
| Challenger silhouette | no 3D layer, no draw route, no box, and colanim 80 had no script row | box and fighter draw; the fighter is not yet black: battle slot 0 and the transient slot drop the colanim modulate (slot 1 shows it) -- open |
| Credits text static, crosshair mangled | the name path's SYInterpDesc header was never fixed (kind 6/512 points); the S2D presenter undid odd rows only for SP_TEXSHUF sprites | fixes applied, verification pending |
| Held barrel glitches when hit | `ftSetupDropItem` was a stub that only cleared `fp->item_gobj`; the damage drop roll was missing | `itMainSetFighterDrop` and the source roll (replay digests re-pin) |
| Master Hand intro "no animations" | not reproduced: Appear plays (finger joints rotate, poses change across captures) | needs the owner's detail |
| Menu select sounds (owner: "just the A select sounds, all menus") | FGM 158 MenuSelect is a four-note rising chime in the source; the pack rendered it on the flat path (first note held: one 120 ms click at DS volume 20 rising to 62 only when an update steps the envelope, which a scene load does not run) | 158, 165, 167, 127 render their whole UCD program; the single-pitch menu clicks (157, 163, 164) follow for balance -- the flat path maps the pre-mixer target linearly where n_env.c squares it, 6-7 dB hot |
| Bonus announcer starts too low | the composite renderer voiced a UCD rest (pitch code 0) as a note 13 semitones down; n_env.c's note op releases the sound instead | rests render as silence and the next note opens a new sound (35 cues change, sizes unchanged) |
| Transitions go black (owner: hold the last frame) | the r64 hold kept the leaving frame only until the next scene's first display write | the display capture unit snapshots the leaving frame into a texture-free bank (B, else A) and the main screen shows it (display mode 2) until the next scene's first complete frame: title, mode select, 1P mode, 1P CSS and the intro now hold with no black (walk probe, `artifacts/bugs/2026-10-02_transition-snapshot`). A battle's load needs every texture bank: its first upload used to end the snapshot under the black cover (intro -> stage 1: 69 held, then 112 black). The held frame now moves to bank C (BG2's bitmap, never a texture slot) at that upload, while the next scene has not yet been handed BG2, and holds until the battle's first presented wallpaper write; the wallpaper's setup preload and the stage owner's draw defer while it holds. Walk: intro -> stage 1 held 174 VBlanks, 5 black. VS (playtest, Castle): SSS -> battle held 165, 5 black; battle -> Results unchanged (no free bank at the exit: held 45, 3 black). 10-03, a 1P battle's exit (no texture-free bank: A and B hold 256 KB of live blocks, D the released fighter texels the frame still reads, C the wallpaper it shows): the wallpaper is copied out of C, C captures one composited frame over the wallpaper's average colour as backdrop, the wallpaper fills that key through BG2's affine, and the frame moves to D (`2b853e8a60f`); D outlasts the tally's texture reset, BG2 bake and OBJ uploads, and the tally fills the source's framebuffer photo from it, so its background is the darkened last frame as on the N64 (`sc03`). Hyrule exit (walk, `sc03`): held from the exit to the tally's first frame, 67 VBlanks, none black; the capture shows two frames of the 3D over the average colour (was 15 held, 82 black). The tally's darkened BG2 bake itself took 61 VBlanks (three divides a tap): exact multiply and once-converted rows, 23 (`8038280adc7`) |

### Owner r69/r70 playtest (2026-10-02)

| Report | Cause | State |
|---|---|---|
| VS OPTIONS: no visual or audio feedback; VS START: no visual feedback ("should turn white when SFX plays") | the VS menu's A handler only routed; no pressed surface existed | confirm cue and a baked _SEL surface (white face, black text) on START and OPTIONS, Options' Backup Clear and the Data rows (`79065e15b75`) |
| Bonus 1/2 Practice select visually broken and slow | its SObjs went to the source-2D presenter, whose 64 KB OBJ bank cannot hold the grid | both selects present through the 1P select's native owner with a BONUS_* bake (1P grid texel for texel; no time/level/stock column; card 33 px right; title toggled in place; the puck fighter's records); 60 fps (`79065e15b75`) |
| 4P VS CSS freezes (r70: "multiple freezes during 4p CSS", "froze at CSS after a 4P match") | both spun in ndsPreviewPackLoadHalt(20), a preview with no native owner. (1) `b0bdd52ad1d` kept the renderer caches across status changes, which had also been the only memo/plan reset when a fighter is made: a preview rebuilt into the same FTStruct, GObj and root DObj replayed the old preview's freed DObjs (validate reject 7, no materials). (2) After any match with Kirby, the select's Kirby read joint 6's model part through a stale gFTDataKirbyMainMotion (the swap-in copy table was installed only over NULL): 6 of 7 roots (reject 3) | slot draw caches reset at fighter creation and display registration (`13348c26f64`); the preview copy table installed whenever it is not (`aedcfa4abf3`). Walk soak (scratchpad `css4p.ps1`, slots 2/3 CPU DK and Kirby): 4P select, 4P match, Results and the select again with Kirby drawn |
| Bonus practice stage: native failures (found on the walk, not reported) | `sc1PBonusStageMakeTimer`'s count-up digits (Interface GObj, link 23) have no native route: SPRITE / NO_PROGRAM 0x3f80017 every frame | see r71 |

### Owner r71 playtest (2026-10-02)

| Report | Cause | State |
|---|---|---|
| "Bonus CSS freezes often" | a data abort on a revisit, in mnPlayers1PBonusMakeFighter (`mnplayers1pbonus.c:1346`): the slot still held the last visit's fighter GObj. Overlay 29's BSS was zeroed by its DMA load on every N64 scene entry, so the source never clears the slot; the DS translation unit stays resident | the StartScene wrapper zeroes the slot (`e3b8e5ee7dd`). Random-pad soak (scratchpad `bonusstress.ps1`: stick sweeps, A, B, C-right through both selects, practice stages and B-out re-entries): 15,000 frames, no exception or stall (before: abort at frame 383) |
| Board the Platforms as Kirby "started the stage without fully rendering the map structure" | the stage owner refused the packet at topology (reject 4, step 10: 5 of 17 DObjs). The collector refused every hidden DObj, and Kirby's board starts with a rail carrier and three of its animated rails hidden (they animate since `67670e1dacb`) | the collector admits hidden DObjs; the per-frame hidden mask skips a binding while its DObj or an ancestor is hidden, as gcDrawDObjTreeDLLinks does (`9f46db245fa`). Walk: stage rejects 0 |
| Bonus practice count-up timer (the walk's native failures above) | no native route | the lower HUD draws it from the source's six digits and its SObj visibility (two marks baked into `battle_hud.bin`) (`56ab441dc9d`). Walk: 0 native failures through the stage, `0'01"73` on the lower screen; gate digest identical, WORK-H 918,912 / 1,289,152 (layout noise against 915,968 / 1,286,848) |
| (walk) "FPS 0.0 UP 0.0" on a bonus select revisit | debug text only: the bonus selects print no FPS row, so the battle's last line stays | not a stall: a random pad starts a practice from the revisited select (53 -> 19 -> 53) |
| BUGS.md: "Failure" and "Complete" draw wrong (bonus stages and campaign) | the common announce letters' OBJ cells (end bank) and palette 8 were cached for the life of the ROM; TIME UP / GAME SET and other scenes' OBJ presenters overwrite both, the 12-cell cache could not hold COMPLETE! and FAILURE together, and FAILURE's palette key equalled the never-written sentinel | cache per battle and per end-bank layout, palette compared whole (`215a3e6ff78`); random-pad soak: FAILURE, COMPLETE!, FAILURE, COMPLETE! in source colours |
| BUGS.md: attack VFX lost against Master Hand as Kirby; VFX sometimes missing on the Fox and Master Hand stages | efdisplay.c's particle displays on links 18/15 (G_RM_CLD_SURF) and 25 (G_RM_XLU_SURF) compare no Z; the DS depth-tested them, so a spark centred inside Master Hand or behind a stage part was hidden | such passes draw at a foreground painter depth (`6942a109813`); ten hit sparks on the hand captured in front; gate digest identical |
| BUGS.md: Master Hand's intro has no animation (fingers still until GO) | none found: MH plays Appear (status 252) for its 600-frame animation, ending at GO; the walk's joint angles match a reference decode of the animation file (FTMasterHandAnim033) at frames 3, 39, 79 and 119; the Wait that wiggles the fingers starts at GO, as in the source | open question for the owner |
| BUGS.md: credits text sometimes not drawn (DK) | not reproduced: Master Hand -> ending -> credits as DK drew every name in 14 captures | open. The one SPRITE native failure a frame the ending and the credits recorded was the menu fill sink reading their natively drawn camera, light and fade words (`6c2b9d2a69d`): 0 since. 10-03: the credits' blacked-out tail still recorded 177 SPRITE failures a campaign -- its draw sets scene_curr = Startup with SYVIDEO_FLAG_BLACKOUT and keeps drawing the text boxes for the 60-frame roll-end wait; the startup-logo test now reads the scene being run and a source-2D scene under blackout draws no sprites (`eb040d98fa8`): 0 from stage 13 through Congratulations, and 0 over the whole walk (stages 0-13, both bonuses, ending, credits, Congratulations) |
| BUGS.md: ending room "really slow" | VBlank PC sampler: 3.6 VBlanks a frame; every room list missed the stage fast lane (the lane admits nothing while the oracle is on, and only battle turns it off), then paid the entry-effect probe and the adapter body | the room submit draws with no oracle and its baked roots take a fast-lane route (`bdf10290a65`): 2.47 VBlanks a frame, the CPU 41% idle (the rest is the geometry engine); captures pixel-identical. 10-03 walk: 216 of 225 room frames within 2 VBlanks (96%) |
| (found by the board census) Fox's Board the Platforms: Fox fell to FAILURE 0.9 s after GO, untouched | the 1P spawn (-6750,-3146) sits over layer-1 DObj 11, a platform its script places on its path at frame 0; the layer's MatAnimJoint table holds four 1,326-command texture cycles, the event32 plan held 640, and the refusal (reason 11) declined `gcAddAnimAll` for the whole layer -- the third such layer after Congo Jungle and Kirby's board | plans live in the ledger's free tail (no static array, -7,680 B), Fox's board gets a 7,168-entry ledger (live high-water 6,741) (`79792bd6fb6`). Lab walk: 0 refusals, 9 animated layer-1 DObjs (was 0), Fox stands on the board |
| BUGS.md: low performance in Board the Platforms | per-board pacing (lab census build, VBlanks a frame): Mario, DK, Captain, Ness 2.0; Kirby 2.15; Samus, Link 2.45; Purin 2.8; Fox, Pikachu 3.0; Luigi 3.2; Yoshi 4.0. A lab float census (every 1,024th soft-float call's return address) put 84% of Yoshi's board's soft-float calls in the arc-length bisection kernel (`ndsIxAdd`/`ndsIxMul`): ten Bezier platforms a frame turned the four path slots over every call | sixteen path slots, one per moving owner (`fb765364bf5`): Yoshi's board 4.45 -> 3.59 VBlanks a frame (walk ROM), soft float 26% -> 2% of the PC samples. 10-02 re-measure (practice, idle player, share within 2 VBlanks): Mario/DK/Captain/Ness 99%, Kirby 92%, Link 90%, Samus 78%, Purin 16%, Fox 14%, Pikachu 4%, Luigi 3%, Yoshi 0%. The platforms' arc-length solves repeat on every loop of their scripts and the 64-entry memo held a few ticks: a scene-heap memo keyed the same way (up to 4,096 entries, sized to the heap) answers every later loop -- Yoshi 0% -> 88%, Pikachu 4% -> 89%, Luigi 3% -> 48% (91% once the first loop has filled ~2,980 entries). Static stage bindings pinned from a binding census (`_BLOB_RIGID_MASKS`, board GX ceiling 48 -> 64 KiB): Fox 14% -> 49%, the rest within noise. 10-03, phase timing by breakpoint stamps (scanline clock) and a lab split of the platform path: Purin's board draws its platforms through the baked per-DObj route at ~495K ticks a frame (26 roots, 10 visible) and its sim spends ~228K a frame in mpCollisionPlayYakumonoAnim. Three exact cuts: the owner texture memo keyed prim/env with their alpha bytes, which the resolver's texture key never reads, so the blinking lights' alpha steps refilled it every frame (bind 88K -> 29K, verify mode 1,734 hits 0 mismatches), and baked groups take their own memo set (the hashed set thrashed on some layouts); the yakumono index is one table per call instead of a 64-slot scan per DObj (31K -> 6K); the bounds update takes each yakumono's integer vertex extents once and adds its translation four times instead of per vertex (57K -> 22K, valid-box precondition kept). Within 2 VBlanks: Fox 49% -> 73%, Samus 78% -> 93%, Link 90% -> 99%, Kirby 92% -> 99%, Luigi 48% -> 51%, Purin 17% -> 22%; four-CPU gate digest identical, WORK-H P95 -5.2K. The wall and floor sweeps then take one candidate mask per call over kinds with 8+ groups (the reject's extent test, computed once; `02d2677f28e`): Purin 22% -> 33%. Purin was then open (sim ~430K a frame: yakumono joint/material anims 119K, collision ~107K; platform PIM world 76K incl. ~1.5 stage-world-cache overflows a frame, state ops 67K). 10-03 after `9f184038139` (practice, idle, ~290 frames): Purin 71% within two VBlanks, 58% with gNdsItemPreCull 0 on the same ROM (the board's bumpers skip their off-screen draws; the rest is its baked platforms' per-vertex emit). VBlank PC samples: 44% idle; the draw's per-root matrices lead the rest (world build, camera copies, modelview multiply ~26% of busy samples), the off-screen roots paying them before their cull |
| BUGS.md: "some stuttering during heavy fighting" | an SFX could take the BGM stream's waiting channel (14/15 read free until the seam starts them), and every SFX start synchronised with the ARM7 sound server, which runs below the BGM refill | the FGM picks its own channel off the BGM pair and reads Calico's auto-updated mask (`30973a4b778`); replacing soundPlaySample also dropped libnds' constructor that called soundInit, so the port now calls it. Walk: 12 of 12 SFX, 0 failures. Owner to re-check |
| (found on the walk) the 1P campaign faulted in the Giant DK battle | libnds' `vramBlock__allocateBlock` splits a VRAM block with a malloc it never checks; libnds books a node per texture and per palette (and a record per palette) in libc, the palette manager held 303 blocks, and libc's top chunk was down to 624 B. The 09-19 shell reserve (0x9100) was sized for four-CPU VS | GL uploads refuse to take libc under 4 KB (the texture cache evicts and retries), and the reserve is 0xA000 again (`0d0a754568c`). Walk stages 0-11: no fault; libc low 13,160 B through Giant DK, 3,944 B in Kirby Team with 383 uploads refused and retried |
| BUGS.md: low performance in Race to the Finish | natural play (pace3, CPU-driven human): 41-47% of 900 frames within two VBlanks depending on the path. Phase-tagged VBlank PC samples (`dGCCurrentStatus` + current GObj link): draw 33%, fighters 29%, items 20% (three rolling barrel bombs, four bumpers), frame-level 12%; map collision 26% of the work. ~184 wall sweeps a frame (source mpprocess: five per side per object step), and the Race keeps every line kind in ONE group spanning the course, so the group reject fired on 3.6% of them | groups keep their lines' own merged spans and the wall wrappers answer an all-static miss before the sweep's prologue (`3543009dcac`): wall rejects 3.6% -> 94%, floor 11% -> 66%, every sweep/hit counter identical; same-path share 47.1% -> 53.6%. Four-CPU gate digest identical, WORK-H P95 -10.6K. Left: items' collision and hit searches, draw. 10-03: the campaign walk's CPU player finishes in ~210 frames and reads 89% within two VBlanks on the current build (lab split: stage DL ~125K, collision ~59K a frame, frames 40-140); the owner's slowdown needs a human-length run to measure. 10-03: the median frame drew three rolling barrels (146K; ~21K an off-screen one) and four bumpers (61K, ~13K each, nearly all off screen) before the lists' own plane tests rejected them; a sphere at the item's root against the camera's side planes now skips a wholly off-screen TaruBomb or GBumper, and the wave-1 emit converts each vertex once (`9f184038139`): within two VBlanks 47.7% -> 58.2% (900 frames from GO, gNdsItemPreCull 0/1, same ROM) |

Intro fighter stills (owner: rendered stills). The shipping intro is static
and blits `assets/intro/*.s1i` (`ndsSC1PIntroBlitStills`), baked from this
renderer by the lab ROM `NDS_1P_INTRO_BAKE=1`
(`scripts/menus/bake_1p_intro_stills.ps1`, packed by
`scripts/menus/pack_1p_intro_stills.py`; the stills are ROM-derived and stay
out of the public repository). 201 stills: every player card (cards 0, 1, 3 x
12 kinds x 4 costumes), every ally card, the VS fighters of every battle stage
(the Yoshi, Kirby and Polygon Teams composited from one member per boot) and
the recolours the source applies. Found on the way: costume accessories
(Purin's bow and hats, Pikachu's hats) were lost by the draw capture -- Purin
in costumes 1-3 declined everywhere, Pikachu drew hatless -- now bound to their
joint and carried by an Accessory root program; camera xobj kinds 12-17 (the
Reflect LookAts the intro's stage cameras use) had no view.

Poses (owner 10-01: "different poses and different scale"): the intro's
IntroL/IntroR statuses select submotion rows 13/14, and their animation
symbols (`llFT<Kind>AnimPose*FileID`, the team poses, Master Hand's, the
figure's DollFall/DollRevival) were port stubs with no file behind them. An
unresolved token leaves the figatree heap untouched, so every intro fighter
replayed his DemoNull Wait -- Mario in profile, Link upright, every team member
on the formation origin. The generator now emits the 57 1P demo rows
(`NDS_1P_DEMO_ANIM_ASSET_ROWS`: token registry, path table and staging in
lockstep, checked by `test_results_demo_submotion_routes.py`), and the re-bake
matches the N64 frame (Mario three-quarters with his fist up, Link's diagonal
sword, 18 Yoshis, 8 hatted Kirbys, the Polygon crowd).

## Source route contract

Use `dSC1PGameStageDesc`, its enum and manager branches; table entries with placeholder venue IDs for bonus dispatch are not battle venues to instantiate.

| Sequence | Encounter | Source venue / content dependency |
|---|---|---|
| 1 | Link | Hyrule; first natural campaign fight |
| 2 | Yoshi Team (18 total) | YosterSmall; source replacements/colors/traits |
| 3 | Fox | Sector |
| 4 | Bonus 1 | Player-specific Break the Targets board |
| 5 | Mario Bros. | Castle; Mario/Luigi plus the source-selected ally |
| 6 | Pikachu | Yamabuki |
| 7 | Giant DK | Jungle; player and two source-selected allies |
| 8 | Bonus 2 | Player-specific Board the Platforms board |
| 9 | Kirby Team (8 total) | Pupupu; source two-at-once team and copy configuration |
| 10 | Samus | Zebes |
| 11 | Metal Mario | Metal / Meta Crystal |
| 12 | Bonus 3 | Race to the Finish / Bonus3 |
| 13 | Fighting Polygon Team (30 total) | Zako / Duel Zone |
| 14 | Master Hand | Last / Final Destination |

The manager separately handles challenger fights and ending/progression transitions. Derive exact enemy concurrency, stocks, handicap/CPU traits, timer/item rules and difficulty parameters from the table plus setup functions, not from total-opponent counts. Preserve per-entry all-item toggle semantics where the source sets them; no item-off campaign shortcut qualifies the original route.

## Package: entry and first ordinary fight

**Outcome:** Main menu→1P menu→1P CSS→intro→Mario versus Link/Hyrule through source campaign setup, with the selected difficulty/stock/player/costume preserved.

**Dependencies:** P2-1 bounded preview service, Link/Hyrule native content and a valid scene memory profile. Reuse compact previews. Campaign source selection remains authoritative; do not replace it with a VS descriptor, initialize battle state twice or replay startup only for a probe.

**Proof:** Natural menu input, setting changes and back/cancel, Intro animation/audio, countdown/GO and real fight behavior. Measure the actual startup/transient and active-scene floor. A very small free minimum cannot be labeled successful admission just because the first frame appears.

Cycle-2 proof status (2026-09-13):
- [x] Natural Main Menu → 1P Mode → 1P CSS entry.
- [x] Source CSS setting/costume changes plus back-out and re-entry.
- [x] Source 1P intro animation/audio completes; 2026-09-14 heap proof keeps the source full-file Intro residency (148,784 B exit free) because compact Link reaches a native-owner refusal.
- [x] First ordinary Mario vs Link/Hyrule fight reaches GO and sustains 600 presented fight frames.
- [ ] Victory/tally/next-stage transition — 2026-09-14 guest-side ordinary input now reaches a natural win plus source StageClear (`CPTALLY-SHOT`/`CPTALLY-FINAL`) with a non-clear tally capture and 38,068 B transition heap low-water. Closure remains open because stage-1 Intro OOMs before `CPNEXTBATTLE` (144,640 B request, 120,164 B free), and native/graphics failure counters are nonzero.

**Exit:** This natural prefix works and remains repeatable. **Stop:** Name the failed source→resource→native→output stage; preserve already-working prefix evidence.

## Package: common victory, tally and retry transitions

**Outcome:** Natural fight completion reaches tally and next-stage routing; defeat reaches source continue/Game Over logic.

Keep run totals/difficulty/source level-drop and remaining stocks persistent only where specified. Reset scene-local fighter/actor/intro/tally state on each entry. Cancel pending preview/asset/audio work before its owning arena is retired. Continue score arithmetic must match the source's truncation/order, not an approximate integer shortcut assumed equivalent.

**Proof:** Actual win and loss, Continue Yes/No/timeout, retry, repeat win, exit and re-enter. A direct-boot scene can prove its local display but cannot close transition wiring. Host edge tests cover arithmetic/branches; a natural route proves callbacks/events are actually reached.

## Package: ordinary and ally encounters

**Outcome:** All ordinary match descriptors and ally fights come from the manager's real source configuration.

Verify substituted opponents/costumes where the player changes the source selection, ally eligibility/randomness, team membership, damage/credit and CPU traits. Mario Bros. uses Castle, not Mushroom Kingdom. Giant DK's two allies exercise four instances with variant-specific scale/camera and memory. Link the ordinary stage contracts rather than duplicating their geometry work.

**Proof:** Source table/actual-C setup comparisons across allowed selections and difficulty boundaries, plus natural ordinary/ally fights and next-stage transition. Shared mechanics already qualified in P2-2 remain evidence; campaign setup/state persistence still needs its own engagement.

## Package: Yoshi Team

**Outcome:** The whole source team runs on YosterSmall with correct simultaneous enemies, variation cycle, spawn placement, replacement, HUD/remaining count and final completion.

Use the existing team spawn/respawn machinery and source total 18. Preserve color/trait/stock selection. Bind replacement instances to the proper native/pose/costume data; do not preload a roster-wide closure by accident. Prove repeated replacement and scene peak/floor across the full team, not one Yoshi death. Campaign small-stage assets/bounds are not the VS Yoster profile.

## Package: Kirby Team

**Outcome:** All eight opponents, source simultaneous count and copy loadouts work visibly and mechanically through the final transition.

Use source shuffled/final copy selection and hat/modelpart/article resources. `fighters/kirby.md` owns copy capability semantics; this package owns campaign population and resource lifetime across replacements. Prove copied projectile/effect creation, correct bodies/hats, cleanup and final tally. A plain Kirby mirror test does not cover the team.

## Package: Metal Mario and Giant DK

**Outcome:** Each variant retains source attributes/resistance/scale/material/audio and source battle/ally configuration.

`fighters/variants.md` owns exact variant deltas, with Meta Crystal/Jungle venue contracts. Avoid declaring an absent voice or cheap model from memory. Prove collision/hurtbox/knockback/camera meaning under scale and the natural win/next-stage path. Charge instance/capability bytes even if an immutable model is shared.

## Package: Polygon Team

**Outcome:** All source Polygon kinds and the full 30-opponent sequence work with correct traits, concurrency, replacement and final completion.

Reuse existing Polygon admissions/native exports and source motion dependencies. Derive each kind's allowed behavior rather than assume no specials or automatic cheapness. Prove that kind replacement does not leak resident data, reuse wrong material/pose ownership or grow live objects over waves. Test source final-KO/score logic and transitions; prevent duplicate completion during simultaneous deaths.

## Package: Master Hand and Final Destination

**Outcome:** The actual campaign reaches the boss, renders/executes its full source attack and child-weapon set, displays HP meaning, defeats it and reaches the source tail.

Reuse Boss imports/export and Last stage packet. `fighters/master-hand.md` owns attacks, projectiles, hit behavior and resource costs; `stages/final-destination.md` owns background/camera venue integration. Do not leave a refusal solely because an old comment says the export is still in flight. Conversely, an exported model does not prove the full attack/weapon closure.

**Proof:** Source-driven attack-family coverage, moving/off-screen behavior, damage/HP/defeat, native children/audio and natural end-of-fight transition. Cover difficulty-dependent source parameters. This workload needs measurement; four-CPU VS is not an automatic bound for boss geometry, background or attack bursts.

## Package: Bonus 1 and Bonus 2

**Outcome:** Mario's two boards first, then every one of 24 source board identities; both campaign and standalone-practice callers work.

`stages/bonus-stages.md` owns source collision/object placement, Target and platform rules, timer/failure/reset and per-fighter movement requirements. Reuse generated boards; do not author 24 courses from scratch. Distinguish campaign timing/scoring from practice records. Every board needs a complete clear and failure/restart proof, not just scene admission.

## Package: Race to the Finish

**Outcome:** The real Bonus3 course/hazards/timer/camera reaches source completion and tally.

`stages/race-to-the-finish.md` supplies the corrected contract: grounded Detect-material completion, animated GBumpers and TaruBomb spawns. No multiple-exit score-tier or forced-scroll assumption is carried from the old sketch. Source camera/timer/scoring callers decide those details. Test a natural full run, timeout/failure and another entry with reset counters/actors.

## Package: score, progression and ending

**Outcome:** Run events produce the correct tally, 58 source bonus predicates/values, continues, records, challenger selection and completed-character state, then the source ending/congratulations/credits flow.

Use the actual bonus enum/table and host test harness. Cover every predicate/data row with positive/negative or source-table evidence as appropriate; use representative natural engagements to prove event capture. Do not force 58 separate ROM rebuilds. Check score truncation/caps/order, continue handling, final fight and all related save triggers.

P2-7 owns persistence and unlock predicates; this package emits their correct events. Test exactly-once updates on replayed transitions/retry, loss/win challenger branches and the proper return menu. Ending/cinematic assets, audio, shooting/interaction and skip behavior follow source; original presentation is not “polish later.” Credits interactivity is verified from the source scene, not guessed from its label.

## Package: campaign qualification

First complete Mario start-to-credits naturally, with the required difficulty coverage from the goal/phase contract, then qualify the remaining eleven characters and all their bonus boards. Use source table tests to cover combinatorial data and natural runtime cases to cover distinct behavior/resource families. Do not claim a full matrix from one playthrough or force identical redundant full runs when unchanged proof already covers the same behavior; record exactly what each run covers.

Include all difficulties, relevant stock/continue boundaries, alternate player/costume choices, repeated entries, waves/variant/boss peaks, endings/challengers/save reload and source-derived audio/presentation. Every new screen must hold 30 Hz presentation and every workload meet its applicable final gate. The registry and existing scene-capable harnesses remain the test system; this plan adds no per-function proof-mode fleet.

## Exit checklist

- [ ] Natural menus/intro/fights/tally/retry and all route entries work with correct state ownership.
- [ ] Yoshi/Kirby/Polygon full teams, variants and Boss have complete behavior/native/output/lifetime proof.
- [ ] All bonus boards and Race complete and fail/reset correctly through their real callers.
- [ ] Score/bonuses/continue/progression/records and ending/credits are source-equivalent.
- [ ] All-character coverage, resource bounds, required cadence and owner review are satisfied.
- [ ] Feature-enabled shipping configuration is verified; flag-off safety or imports alone are not acceptance.

## Source and retained evidence

Repository/source baseline: `907c46daffbec55477459cc56e83dfc9a417dabb` (September 10, 2026). This revision defines work and acceptance; it does not claim a new build or runtime pass. Current state belongs to `docs/archive/P2_EXECUTION_BOARD.md`; owner symptoms belong to `docs/BUGS.md`.

- `src/import/battleship_sc1pmanager.c`.
- `src/import/battleship_sc1pgame_runtime.c`.
- `decomp/BattleShip-main/decomp/src/sc/sc1pmode/sc1pgame.c: dSC1PGameStageDesc and dSC1PGameComputerDesc`.
- `decomp/BattleShip-main/decomp/src/sc/sc1pmode/sc1pmanager.c`.
- `decomp/BattleShip-main/decomp/src/sc/sc1pmode/sc1pstageclear.c`.
- `decomp/BattleShip-main/decomp/src/sc/scdef.h: SC1PGame bonus enum`.
- `decomp/BattleShip-main/decomp/src/gr/grbonus/grbonus3.c`.

[Pre-revision document and its source pins](https://github.com/rockenrooster/Smash64DS_Port/blob/907c46daffbec55477459cc56e83dfc9a417dabb/docs/archive/p2/P2-6-one-player.md). The bundle installer preserves that document verbatim under `docs/archive/P2_PLAN_BASELINE_2026-09-10/p2/P2-6-one-player.md`. Use retained investigations only when relevant; superseded diagnoses are not new implementation instructions.
