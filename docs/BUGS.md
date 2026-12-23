**Follow Bug fixing workflow contained in `BUG_FIXING_PROCESS.md`.**
AI Agent should mark fixed items with **FIXED** prefix or a 100 char summary (or less) if not fixed yet, always using ** ** to encapsulate agent added text.
(Investigation details live in `docs/archive/p2/BUG_NOTES.md`; this queue stays lean.)
**Owner: removal from this file means FIXED; absence never means a symptom was unreal.**

treat anything not going through native renderer a failure.

**Plan and evidence: docs/archive/p2/REMAINING_BUGS_IMPLEMENTATION_PLAN_2026-09-22.md**

Owner notes: This isn't meant to be comprehensive, just my quick observations:

Main Menus:
-VS options
-CSS Bugs still present and need to be fixed:
    -**FIXED** delay between cursor hover and 3d fighter preview rendering. **2026-12-22: finished on the PC, read ahead: there 1 VBlank after the cursor stops.**
-Yoshi:
-Link:
-Pikachu
    
-Samus
-Kirby
-Jigglypuff
-Captain falcon
-Ness
-General
Stages:
-peaches castle: 
-Zebes: 
-Yoshi's Island: 
-SectorZ: **FIXED** Kirby or Captain Falcon as fourth player crashed as they came in. **2026-12-23: four such matches run; the cause went 09-28.**
-Saffron city: **FIXED** the pokemon garage door hazard is always open. It should close and open periodically. **2026-12-23: seen open and shut in one match.**

Audio:
-CSS and SSS: **audio is delayed (owner report 2026-09-27). 2026-12-23, emulator: menu sounds start in the refresh they are asked for in; a real console has to tell.**
-In match: **hit effects and audio cues can sound a little glitchy, as if the CPU can't keep up (owner report 2026-09-27). 2026-12-23, emulator: 158 cues in 30 s, none lost, 13 ms late, 31 at most.**
