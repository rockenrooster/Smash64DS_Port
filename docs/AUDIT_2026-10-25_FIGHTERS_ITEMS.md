# Audit 2026-10-25: fighters, attacks and items (SFX, VFX, hitboxes, logic)

**State, 2026-12-23.** The owner had put this list aside and took it up again: "ok you can
implement all 11 of those". Rule for all of it: measured, and in only if it costs no frames.

| ID | State |
|---|---|
| L1 | done, 45b1a593c11 |
| L2 | done, 766d4d14f0b |
| L3 | done, 18332ff6542 |
| V2 | done, b7eaba80235. Nine ids (41 to 49) stood under the wrong fighter as well: the decompilation's names of them are in another order than its table |
| V1 | done, 2974ffe7f6e: orbs, sparks, the Star Rod's trail, the small shock, the fire spark |
| V5 | done: the victim's colours b7eaba80235, the dark cross and Ganondorf's purple explosion 927cfcca428 |
| V6 | done, b7eaba80235 |
| V3 | done: the source's switch without substitutes 0d2ddaa7c74, the pieces of crates and barrels e1593d42c36, stone puffs and Sheik's smoke |
| V7 | done, a32fe5f78db |
| V4 | done, 488c9ba2665: `src/port/nds_ft_slope.c`; level floors, which are most, cost a flag test |
| S1, S2, S3 | done, b8075a5b6f7: 18 sounds, five more than listed here |
| L4, H1 | left as they are |

**Found since, on the same day,** by asking what this audit did not ask. Three of them are one
mistake: the loader turns a file word by word, and what is smaller than a word must be put
right after that. `scripts/fighters/test_turned_fields.py` now names, for every type in the
files, who does so.

| What | State |
|---|---|
| Items: crates, barrels, capsules and eggs had each other's weights, and so had every four kinds after them. No stage ever gave a crate, all gave eggs | done, 670d6b837f9 |
| Falcon Dive held its victim with x and y exchanged | done, a7c5e95a5ae |
| The hits of Venusaur and Porygon (Saffron City's door) were read undecoded; the first never came | done, a7c5e95a5ae |
| No fighter had a shadow: `ftShadowMakeShadow` was empty | done: `src/port/reloc_backend_fighter_shadow.c`, 6K ticks a picture for four, no frame lost |
| Whatever the source draws over the fighters without asking the depth (flashes, flames, dust, sparks) was cut off by them, in every ROM so far: the repair of 2 October stood in a branch no ROM builds | done, 09cc3f2bb2d |

How it was asked: which functions of the source does the linked ROM have only as a shell
(`bx lr`, or a constant)? Forty-one, and besides the shadow, V4 and V7 they are the N64's own
hardware, rumble, debug screens and what the native renderer replaces.

Owner request (2026-10-25): "audit for missing sfx, VFX, hitboxes, correct
logic, etc on all items, all fighters and all their attacks", then "also audit
for any potential bugs that may be missed".

**Method.** Static, no emulator runs (another session was building). Every
finding below was checked against what the play ROM actually links
(`builds/play-p8v/smash64ds.elf` and its `.map`), not only against source, because
many port shims are weak and lose to a strong copy. Inputs:

- decomp motion scripts (`decomp/.../src/relocData/*Motion.c`, `201_FTCommonMoveset.c`,
  the `scsubsysdata*.c` select/results scripts): 1,992 scripts, every sound, voice,
  effect, colour-animation and hitbox event;
- the P4/P6 exports (`builds/p4-staging/export-x/*/events.json`): every command of the
  19 contents and Kirby's powers;
- the DS sound packs (`FULL_COVERAGE_IDS` in `scripts/sfx/render-audio-fgm-phase-pack.py`,
  `builds/play-p8v/p4/audio/fgm_p4.json` and its alias rows);
- a function-by-function diff of every port copy and port rewrite against the decomp
  function of the same name (891 functions in the copied `src/import` files, 538 port
  rewrites), each divergent one resolved to its linked object.

The census scripts are not committed (scratchpad); the facts they produced are below
with file references, so each row can be re-checked by hand.

## Findings, most severe first

| ID | Area | What | Where |
|---|---|---|---|
| L1 | Logic (collision) | Default map collision runs only the floor branch; walls and ceiling are skipped | `src/port/reloc_backend_shims_fighter_status.c` `mpCommonRunDefaultCollision` |
| L2 | Logic (1P) | 1P bonus attack/defend counters are never incremented | `reloc_backend_shims_fighter_status.c` `ftParamUpdate1PGameAttackStats`, `ftParamUpdate1PGameDamageStats` |
| V1 | VFX | Five effect descriptors draw nothing: hit-debris orbs and sparks, Star Rod sparks, ShockSmall, FireSpark | `src/import/battleship_wpmanager_core.c` `lbCommonDObjScaleXProcDisplay` (empty) |
| V2 | VFX | 14 colour animations have no descriptor row, so the request is dropped (Falcon Punch glow and flames, Spin Attack, Screw Attack, Falcon/Dark Dive, Bat, Star Rod, Bob-omb fuse flash, Hammer end flash, Master Hand) | `src/port/reloc_backend_compat_shims.c` `dGMColScriptsDescs` |
| V3 | VFX | `ftParamMakeEffect` rewrite: BoxSmash (DK and Lanky entry barrels), Kirby Stone puffs and Remix effect ids make nothing; six kinds draw generic substitutes | `src/port/reloc_backend_shims_fighter_effects.c` `ftParamMakeEffect` |
| V4 | VFX | Slope contour is a no-op: feet never plant on slopes, lying fighters never tilt | `src/port/reloc_backend_shims_fighter_parts.c` `mpCommonUpdateFighterSlopeContour` |
| S1 | SFX | 9 vanilla move-script sounds are in no DS pack (Link landing/footsteps/air-jump/shield-drop, Link heavy-lift voice, Mario/Fox/Link dizzy voices) | `FULL_COVERAGE_IDS` |
| S2 | SFX | P4 build drops 3 Remix `add_fgm` cues with a warning only (Lanky up-B and taunt voices, Marth's tipper hit) | `scripts/p4/p4_audio.py` `PROGRAM_SOUNDS` |
| V5 | VFX | Remix damage type 7 (SHADOW, Ganondorf's dark hits) shows a normal hit spark | no DS handler |
| V6 | VFX | Pikachu's Quick Attack start flicker replaced by the spark loop | `reloc_backend_compat_shims.c` `sNdsGMColScriptsFighterPikachuSpecialHiStart` |
| V7 | VFX | Kirby's stars on new wall/ceiling/floor contact never spawn | `reloc_backend_shims_fighter_effects.c` `ftParamKirbyTryMakeMapStarEffect` |
| S3 | SFX | Kirby's Falco and Marth copy voice (0x375) not packed | `scripts/p4/p4_audio.py` `played_sound_ids` |
| L3 | Logic | Congo Jungle barrel launch angle rounds after the facing flip (up to 1 degree off) | `reloc_backend_shims_fighter_effects.c` `ftCommonTaruCannShootFighter` |
| L4 | Logic (latent) | `ftParamSetKey` is a no-op: opening-movie fighters ignore their scripted inputs (opening unreachable today) | `reloc_backend_shims_fighter_parts.c` |
| H1 | Hygiene | Proof-only shield branch in the shipping hit search | `src/port/reloc_backend_ftmain_runtime.c` `ftMainSearchHitFighter` |

### L1. Projectiles, items and thrown fighters are not pushed out of walls

The source's `mpCommonRunDefaultCollision` (`mp/mpcommon.c`) runs the left wall,
right wall and ceiling tests (`...AdjNew` + ceiling-edge adjust) before the floor. The
port's version keeps only the floor, with the note "The O2R wall runner does not yet
populate source line/angle state ... deferred". That reason is gone: both fighter
runners got their wall passes back since (`ndsMPCommonRunFighterCliffFloorCeilCollisions`,
BUGS.md #1; `ndsMPCommonRunFighterFloorEdgeLive`, the Peach's Castle board of
2026-09-21), and the `AdjNew` wall functions are live in the ELF.

Callers that lose the wall/ceiling projection:
- every weapon spawned with `WEAPON_FLAG_COLLPROJECT` (`wp/wpmanager.c:329-337`):
  fireballs, blasters, arrows, boomerang, PK Fire, Thunder Jolt... fired point-blank
  into a wall start inside or past it;
- items made from a fighter, weapon or item (`it/itmanager.c:440-448`) and every item
  release or throw (`it/itmain.c:338`);
- Samus's and Kirby's charge ball, Yoshi's up-B egg;
- fighters: Yoshi's spit-out (`ftcommoncaptureyoshi.c:377`), ledge release
  (`ftcommoncliffcatchwait.c:85`) and thrown-fighter release (`ftcommonthrown2.c:54`).

Fix: restore the three source branches exactly as the two fighter runners did.

### L2. 1P bonuses that depend on the moves used never count

`gSC1PGameBonusAttack*` and `gSC1PGameBonusDefend*` are referenced only by
`sc1PGameSetupStageAll` (zeroing) and `sc1PGameAppendBonusStats` (reading) in the linked
ELF. `ftParamUpdate1PGameAttackStats` is an empty body ("P2-6 owns the missing 1P bonus
counters"), and the port's `ftParamUpdate1PGameDamageStats` dropped the four
`Defend` increments of `ft/ftparam.c:1203-1224`. Effect on every 1P stage clear: Judo
Warrior, Hawk, Shooter, All Variations, Smash Mania, Smash-less, Single Move, Special
Move, Item Strike and Cheap Shot can never be awarded, and No Item can be awarded after
item attacks. Fix: restore both source bodies (statistics only;
no VS effect, both gate on `nSCBattleGameType1PGame`).

### V1. Effects whose display callback is empty

`lbCommonDObjScaleXProcDisplay` links as a 2-byte `bx lr`
(`src/import/battleship_wpmanager_core.c`). Weapons were given their own seam and
`efManagerInitEffects` patches four effect descriptors (Falcon Punch, Yoshi's entry
egg, Kirby's two stars). Five still carry the empty callback in the ELF's data
(proc_display word `0x02111cb1` at descriptor + 0x14):

- `dEFManagerDamageFlyOrbsEffectDesc` and `dEFManagerDamageFlySparksEffectDesc`: the
  orbs and sparks `ft/ftmain.c:2740-2749` spawns on every normal-element hit with a hit
  sound level above weak (metal fighters get their dust, which has its own owner);
- `dEFManagerStarRodSparkEffectDesc`: the Star Rod star's trail (`itstarrod.c:299`);
- `dEFManagerShockSmallEffectDesc`, `dEFManagerFireSparkEffectDesc`.

Blastoise's spawn sparks (`itkamex.c:139`) are V1 too. The renderer already handles
these trees' matrix kinds (`renderer_adapter_matrix.c`, kind 0x45 note), so the
likely fix is the same `gcDrawDObjDLHead1` patch the Kirby stars got, after checking
their textures reach the native path.

### V2. Colour animations with no descriptor row

`ftParamCheckSetColAnimID` returns FALSE when a row's script is NULL. Rows absent from
the port table (enum values from `gm/gmdef.h`):

| id | script | seen in |
|---|---|---|
| 44 | SamusSpecialNEnd | Charge Shot release flash |
| 45 | SamusSpecialHi | Screw Attack flicker |
| 49 | LinkSpecialHi | Spin Attack glow and dust |
| 50 | CaptainSpecialN | Falcon Punch glow plus six FlameLR (also Ganondorf, Snake, Kirby's copy) |
| 62 | CaptainSpecialHi | Falcon Dive glow (also Ganondorf, Snake) |
| 68-72 | Boss* | Master Hand's moves |
| 75 | StarRod | Star Rod swing sparkles |
| 76 | Bat | Home-Run Bat smash glow and sparkles |
| 77 | ItemBombHeiCritical | Bob-omb fuse flash (`itbombhei.c` requests it) |
| 78 | ItemHammerEnd | Hammer expiry flash (`ithammer.c:122`) |

Rows 24-31 (Samus and Jigglypuff electric families) are a recorded compromise
(`ftParamCheckSetSkeletonColAnimID`). The 68 transcribed scripts otherwise match
`gm/gmcolscripts.c` command for command, except V6.

### V3. `ftParamMakeEffect` against `ft/ftparam.c:1799-2112`

- Missing kinds: 46 BoxSmash (`212_DonkeyMainMotion.c` Appear1, Lanky's entry: the
  barrel vanishes with no fragments; `itBoxContainerSmashMakeEffect` exists),
  0x4C/0x4D (Kirby Stone start and cancel: Kirby particle bank scripts 2 and 5,
  also unpacked), Remix ids 0x5C+ (0x65 Purple Explosion on Ganondorf's Wizard's
  Foot, motions 0xCD/0xD0; 0x70 White Smoke on Sheik's motions 0xCD/0xD0).
- Generic substitutes instead of the source makers: ShockSmall, DamageFlyOrbs,
  DamageFlySparks(+Reverse), DamageFlyMDust(+Reverse), StarRodSpark, FireSpark. The
  code's reason ("the battle hardware path does not submit" these trees) predates the
  native effect submit; see V1.
- DamageNormal and ShockSmall skip the source's `ftParamGetEffectJointPosition`: the
  electric-damage colour scripts issue ShockSmall at joint -1, so their sparks sit at
  the fighter's root instead of walking the body (the Flame kinds got this fix).
- ImpactWave: no air variant (`efManagerImpactAirWaveMakeEffect`) and no floor angle.
- Quake kinds skip the source's `pkind != nFTPlayerKindDemo` guard.

### S1. Vanilla script sounds no pack carries

Coverage = main pack + P4 pack + P4 alias rows (the P4 pack loads at boot, so this is
every match of the play ROM):

| id | name | scripts |
|---|---|---|
| 76 | LinkLanding | Link AttackAirF/B, four LandingAirX |
| 87 | UnkGrind5 | Link JumpAerial |
| 109 | LinkFoot | Link Run |
| 371 | VoiceFoxFuraSleep | Fox dizzy |
| 406, 414 | VoiceLinkFuraFura/FuraSleep | Link dizzy |
| 434 | VoiceMarioFuraFura | Mario dizzy |
| 411 | VoiceLinkHeavyGet | Link `heavyget_sfx` |
| 634 | CharacterUnkZip5 | Link ShieldDrop |

A build without P4 also loses 68, 84, 95, 110, 118, 120, 291, 631, 632 and 635 (Beam
Sword smash swing, Mario/Luigi footsteps, Fox/Link dash, Link's KO slam...), which the
P4 pack and its aliases cover today. `scripts/sfx/check-fgm-pack-coverage.py` scans C
sources only, which is why script-only ids went unseen. Several of these may be pure forks like the P4 aliases
(`p4_audio.py vanilla_alias`); running that test over every vanilla script id would
settle which need a pack entry and which only an alias row.

### S2 and S3. Remix cues the P4 build drops

`p4_audio.py` prints "has no FGM.asm row" and continues for `add_fgm` cues not listed
in `PROGRAM_SOUNDS` (only Roy's charge is). Every recent build log shows the same three:
0x5F6 LankyUSPBegin (up-B), 0x5F8 LankyHup1High (taunt), 0x35F MONSTER TIPPER (Marth's
forward, up and down smash tipper hit sound, `RemixSetHitboxFGM`). Kirby's Falco and
Marth powers play 0x375 (Kirby/sounds/PHANTASM), which `played_sound_ids` never sees
because it reads only the contents' exports, not Kirby's.

### V4. Slope contour

`mpCommonUpdateFighterSlopeContour` has been an empty body since the ftmain import
(879 `SetSlopeContour` commands; 3 = both feet on Wait/Dash/Turn/landings, 4 = full
body tilt on DownBounce and item swings). Not listed as a compromise.

### V5-V7, L3, L4, H1

- V5: Remix `Damage.asm` makes type 7 SHADOW draw a dark cross (GFX 0x6C) and start the
  SHADOW colour routine; Ganondorf's 14 such hitboxes (and Kirby's copy's 4) take the
  normal branch. No other Remix damage type (stun, bury...) is used by the roster.
- V6: the source's `PikachuSpecialHiStart` plays its sound and falls into
  `PikachuSpecialHiStartLoop` (white/cyan flicker, `gmcolscripts.c:824`); the port
  jumps to `PikachuSpecialHi` (ShockSmall every 2 frames).
- V7: `ft/ftmain.c:1840` calls it for Kirby after every map update; the source spawns
  `efManagerKirbyStarMakeEffect` (packed) per new wall/ceiling/floor bit.
- L3: `I_CLC_RTOD32` truncates the barrel's rotation to whole degrees before
  `* -lr + 90`; the port truncates after.
- L4: `mvopening*.c` drive their fighters with `ftParamSetKey`; matters once the opening
  or attract becomes reachable (P2-7).
- H1: `sNdsStageMPLiveHitDamageLoopShieldStatProofActive` is never set; the branch
  would apply shield damage twice if it were.

## Checked and fine

- Hit-sound table, item/weapon attribute sounds (named and numeric; Link's boomerang
  `sfx 30` is JP-only), select/results script sounds, item code sounds
  (`check-fgm-pack-coverage.py` passes).
- Remix commands 0xD0-0xDC all handled (`ndsP4RunRemixMotionEvents`; 0xDB is resolved at
  generation); every roster content uses the U hit-sound bank; 0 lab fallbacks in the
  play build; hitbox FGM/direction overrides reset at hitbox creation as Remix does.
- Port rewrites compared line by line: knockback, ground-hazard knockback, hitlag,
  shuffle, stale queue and staled damage, damage application, hit statuses, attack
  record clears, hurtbox reset/modify, voice and loop-sound play/stop, gravity, drift,
  friction, fast fall, TransN velocities (P4 multiplier aside), barrel cannon
  interrupt/physics.
- The copied item files differ from the decomp only by adaptations (token offsets,
  DS seams, debug display modes); the linked `itMainGetDamageOutput` and
  `itProcessSetHitInteractStats` are the faithful copies in
  `battleship_item_link_core.c`.
- Weak status-callback aliases forward to their bases; the remaining weak stubs in
  `battleship_ftstatus_inactive_stubs.c` all lose to strong bodies.
- Fighter shadows are removed (`ftShadowMakeShadow` returns NULL): an allowed
  compromise in `PROJECT_GOAL.md`.

## Not covered

No runtime confirmation (all of the above is code and binary evidence). Not
line-audited: P4 donor routines against the Remix assembly, P6 frame data against
Ultimate, the fixed-point hurtbox kernel and CPU AI beyond their tests, the map
collision rewrites (`reloc_backend_mp_*`), Remix items/articles.
