# Archive

Working notes from earlier phases of the project, kept as history. They were mostly written by the AI agents that
built the port, for their own use, so they are dense and full of internal names (task numbers, cycle ids, file
budgets). Each one describes the project as it was when it was written: later work may have changed or replaced what
it says. For how things work now, start at [HOW_IT_WORKS.md](../HOW_IT_WORKS.md).

| Where | What |
| --- | --- |
| `P1_EXECUTION_BOARD.md`, `P1_CLOSURE_PLAN.md`, `HANDOFF_P1_FINAL.md` | Phase 1: the first playable battle (Mario vs. Fox on Dream Land) |
| `P2_PLAN.md`, `P2_EXECUTION_BOARD.md`, `P2_CLOSED_ROWS.md` | Phase 2's plan, task board and closed items: the whole original game |
| [p2/](p2/) | Phase 2's detailed documents: the per-phase plans, per-fighter, per-stage and per-item notes, the renderer and memory designs, and the bug investigation log (`BUG_NOTES.md`) |
| [p2/native-optimization/](p2/native-optimization/) | The plan for the native renderer and runtime optimization, with its task data (read by `planning-tools/`) |
| [optimization/](optimization/) | Performance research, profiling notes and optimization plans from July to October 2026 |
| [reviews/](reviews/) | Design reviews and research briefs |
| `PERF_LEDGER_2026-07_to_09.md` | Performance measurements, July to September 2026 |
| `KNOWN_ISSUES_2026-07_to_10.md` | The ledger of open gaps and tool notes, July to October 2026 |
| `Smash64DS_Runtime2_SwitchPlan.md`, `SRC_REFACTOR_PLAN.md`, `AUDIO_BACKEND_SCOUT.md` | Earlier design and refactoring plans |
| `OPTIMIZE_LIST.md`, `HW_RENDERER_VISIBILITY_FINDINGS.md`, `FTSTRUCT_PARITY.md` | An early optimization wish list, a July renderer checkpoint, and a structure-layout comparison |

`optimization/Smash64DS_Implementation_Plan/` is an imported document package with its own checksums
(`SHA256SUMS.json`). It was moved as it is, so the paths inside it still name its old place.
