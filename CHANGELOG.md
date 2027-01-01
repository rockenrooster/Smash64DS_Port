# Changelog

Every released version, newest first. The time is when it went up on `master`, the version you get with **Download
ZIP**, in US Central time (CST) and in UTC. How to update: [README](README.md#faq). The size and SHA-256 of each version's
ROMs are in [docs/RELEASE/RELEASE_STATUS.md](docs/RELEASE/RELEASE_STATUS.md).

| Version | On `master` since | UTC |
| --- | --- | --- |
| [January 1, 2027](#january-1-2027) | January 1, 2027, 10:03 AM CST | January 1, 16:03 |
| [December 31, 2026](#december-31-2026) | December 31, 2026, 1:02 PM CST | December 31, 19:02 |
| [December 25, 2026](#december-25-2026) | December 30, 2026, 8:08 AM CST | December 30, 14:08 |
| [December 24, 2026](#december-24-2026) | December 30, 2026, with the version of December 25 | December 30, 14:08 |
| [December 18, 2026](#december-18-2026) | December 18, 2026, 9:57 PM CST | December 19, 03:57 |

Wireless play needs the same version on every console. Saves from every version below keep working in the newer ones.

## January 1, 2027

*Released 10:03 AM CST (16:03 UTC).*

- **Crash's jump boxes work.** The metal boxes with an arrow in his Break the Targets and Board the Platforms launch him
  into the air, with their sound. Until now they were plain ground.
  ([#11](https://github.com/rockenrooster/Smash64DS_Port/issues/11))
- **Kirby no longer stays metal.** When he had swallowed Metal Mario and was knocked out, he came back still metal and
  heavy. Now that ends with the knockout, like every other copied power.
  ([#13](https://github.com/rockenrooster/Smash64DS_Port/issues/13))

## December 31, 2026

*Released 1:02 PM CST (19:02 UTC).*

- **Giant Donkey Kong can be beaten again.** Almost every attack went straight through him, so nobody could get past his
  stage in the 1P Game. The versions of December 24 and 25 had this fault.
  ([#10](https://github.com/rockenrooster/Smash64DS_Port/issues/10))

**The build, changed later the same day** (from 1:55 PM CST, 19:55 UTC). The game it makes is exactly the same, so there is no need to build
again:

- The build no longer gets stuck at *setting up MSYS2* when certain internet servers don't answer.
  ([#9](https://github.com/rockenrooster/Smash64DS_Port/issues/9))
- If Smash Remix, Remix EXTRA or devkitPro's packages are no longer available from their original addresses, the build
  uses this project's copies of the same files. (Since 3:32 PM CST for the first two, 4:34 PM CST for devkitPro's.)
- A failed download of devkitPro's packages is tried again instead of stopping the build. (Since 4:34 PM CST.)

## December 25, 2026

*On `dev` since December 25, 11:58 PM CST; released on `master` December 30, 8:08 AM CST (14:08 UTC).*

- **A rare freeze is gone.** A shield that was hit again while it was still going up could stop the game for good.
- **More drawn as on the N64:** Captain Falcon's car, Jigglypuff's Sing, PK Fire, Starmie's stars, Thunder Shock, Kirby's
  warp star and Final Cutter, capsules, Chansey's egg and the ships behind Sector Z. Bombs and the hammer flash before
  their time is up.
- **Skeletons for everyone.** Electric hits show the skeleton of every fighter except Mr. Game & Watch and Meta Knight.
  Before, only Mario and Fox had one.
- **Throws and shots.** Thrown fighters are held in the right place, and up to 32 shots can fly at once instead of 10.
- **Stages move again.** Dream Land's water flows, Whispy makes his faces, and parts of five more stages move. You no
  longer fall through rising platforms, and Sector Z's Arwing keeps to its path.
- **Sound.** The crowd calls every fighter by the right name, and busy fights crackle less.
- **If the DS stops its 3D chip,** the match goes on and the game tries to wake the chip up. (Tested in the emulator only.)

## December 24, 2026

*On `dev` since December 24, 10:31 PM CST; on `master` with the version of December 25.*

- **60 frames per second,** even with four players. The version before ran at 30.
- **Faster menus.** The 3D models on the character and stage selects appear as soon as the cursor stops.
- **More of the N64's look.** Fighters have shadows and stand properly on slopes, moves flash and glow, hard hits throw
  sparks, and broken crates fly apart. PK Thunder and Thunder Jolt have their real shape.
- **18 missing sounds** are back.
- **Items.** Ness's bat reflects shots, and Koffing's gas hits everything around it.
- **A livelier lower screen.** It shows the stage behind the timer and damage. It used to be black.
- **More responsive wireless play.** Your buttons act sooner, and a lost packet no longer holds up the match. (Tested in the
  emulator only.)
- **Safer loading.** The game checks the files a match needs and reads them again if the SD card returns damaged data. A
  card that cannot be read no longer drags a match down to 1 to 3 frames per second.
- **Palutena (Version B)** can get up from a ledge again. Her Explosive Flame is 10% bigger, and her second jump goes 10%
  higher.

## December 18, 2026

*Released 9:57 PM CST (03:57 UTC on December 19).*

- **The first version anyone can build:** one script, `build.cmd`, makes the game from your own copy.
- **Version A** needs only the N64 game and has 30 fighters: the original twelve, 17 from Smash Remix and Smash Remix Plus
  Extra, and Metal Mario. **Version B** also needs Smash 3DS and Smash Ultimate, and adds Ike and Palutena.
- The whole 1P Game, 16 stages for VS battles, all items, and wireless matches for two to four consoles.
- Matches run at 30 frames per second.

**Small updates to it:**

- December 19, 4:08 PM CST (22:08 UTC): Version B comes out the same on every PC, which wireless play needs. Version A did
  not change.
- December 20, 12:52 PM CST (18:52 UTC): the build is much faster. The game did not change.
