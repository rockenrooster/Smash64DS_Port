# Documentation

Start with **[HOW_IT_WORKS.md](HOW_IT_WORKS.md)**: a plain-language guide to how the port works, why it is built the
way it is, and where help would matter most. Then **[DEVELOPING.md](DEVELOPING.md)**: how to rebuild after a change,
run the game and the tests, and the rules. To build and play the game, see the [main README](../README.md).

## Current documents

| Document | What it is for |
| --- | --- |
| [HOW_IT_WORKS.md](HOW_IT_WORKS.md) | The overview: CPUs, rendering, memory, precomputed data, math, wireless, testing |
| [DEVELOPING.md](DEVELOPING.md) | Making a change: rebuilding, running, testing, the rules, debugging |
| [ARCHITECTURE.md](ARCHITECTURE.md) | The rules the code follows: what goes where, and what the renderer, assets and audio must and must not do |
| [DECOMP_MAP.md](DECOMP_MAP.md) | The reference sources under `decomp/` and which one to read for what |
| [VERIFYING.md](VERIFYING.md) | How to build test ROMs, run the checks and measure performance |
| [RELEASE/RELEASE_STATUS.md](RELEASE/RELEASE_STATUS.md) | How `build.cmd` works: the steps, the pinned tools, the reference ROMs, the build-time work |
| [BUGS.md](BUGS.md) | Bugs reported from playtesting, in the owner's words |
| [KNOWN_ISSUES.md](KNOWN_ISSUES.md) | Known gaps and technical notes that are not simple bugs |
| [BACKLOG.md](BACKLOG.md) | Minor bugs deferred for later |
| [STABILITY_AUDIT.md](STABILITY_AUDIT.md) | The stability tests and their results |
| [RAM_RECOVERY_PLAN.md](RAM_RECOVERY_PLAN.md) | How main RAM is budgeted and where memory was recovered |
| [DIAGNOSTIC_REFERENCE.md](DIAGNOSTIC_REFERENCE.md) | Reference for the diagnostic counters and markers the test tools read |
| [PERF_LEDGER.md](PERF_LEDGER.md) | Where the performance measurements are recorded |
| [OLD_MACHINERY_DELETED.md](OLD_MACHINERY_DELETED.md) | Code that was removed late in the project, and how to bring any of it back |
| [PORTING.md](PORTING.md) | The project's running log, oldest first (very long; for looking things up) |
| [balance/](balance/README.md) | Fighter and stage balance changes |
| [../scripts/README.md](../scripts/README.md), [../scripts/tools/README.md](../scripts/tools/README.md) | The scripts and the build, test and measurement tools |
| [../PROJECT_GOAL.md](../PROJECT_GOAL.md) | The project's goals and acceptance rules (fidelity, 30 FPS target, scope) |

## The project's phases

The work was done in phases. Each folder holds that phase's plan and its final status, with per-fighter or per-stage
notes where they apply.

| Phase | What it delivered | Where |
| --- | --- | --- |
| P1 | The first playable battle on the DS | [archive/](archive/README.md) |
| P2 | The whole original game: menus, every fighter and stage, items, 1P Game, modes | [archive/p2/](archive/p2/) |
| P3 | Wireless multiplayer (2 to 4 consoles) | [P3_Multiplayer/](P3_Multiplayer/P3_STATUS.md) |
| P4 | The Smash Remix fighters | [P4/](P4/P4_STATUS.md) |
| P5 | The Smash Remix stages | [P5/](P5/P5_STATUS.md) |
| P6 | Ike and Palutena (Version B) | [P6/](P6/P6_STATUS.md) |
| P7 | Unlocks, saves, cheats and balance | [P7/](P7/P7_STATUS.md) |
| P8 | Stability, memory, speed and code readability | [P8/](P8/P8_STATUS.md), and how it got to 60 pictures a second: [P8/SIXTY_FPS.md](P8/SIXTY_FPS.md) |
| Release | The one-script build and the two versions | [RELEASE/](RELEASE/RELEASE_STATUS.md) |

## History

[archive/](archive/README.md) holds the working notes of earlier phases: execution boards, plans, performance research,
design reviews and investigation logs. They are kept because they record what was tried and measured, including what
did not work, but they describe the project as it was at the time.

## For AI agents

`AGENTS.md` and `CLAUDE.md` at the repository root give the agent workflow. The skills under `../.agents/skills/` hold
porting and DS coding recipes. Keep one fact in one place: update the document that owns a topic rather than adding a
new one, and add any new top-level document to this page.
