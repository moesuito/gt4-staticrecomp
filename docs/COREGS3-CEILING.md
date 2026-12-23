# How much a native renderer can save at most (TASK-090, 2026-12-23)

**Question.** Before more native drawing is written: what does a race frame cost when the 3D of the PS2 pipeline is gone?

**Method (Confirmed).** `GT4_CEILING_DROP_PATH1=1` (`native/mtvu_runtime.cpp`) throws away every packet VU1 sends to the GS, so CoreGS 2.0
draws no 3D at all. VU1 programs still run. The game does not see it: 39,478,966,503 cycles in all four runs. It is a measurement,
off by default, and never a player's setting.

Spec II, recorded lap `george-volta2` (George V Paris, the heaviest track), 3x, no window, plain Release build of rc18, warm shader
cache, RTX 3060 Laptop and i7-11800H, VBlanks 2,400 to 8,032, order full, no 3D, full, no 3D. ms per VBlank:

| | full 1 | full 2 | no 3D 1 | no 3D 2 | change of the means |
|---|---|---|---|---|---|
| CPU of the whole process | 37.4 | 31.4 | 17.7 | 19.6 | -46% |
| GS thread CPU | 17.8 | 14.6 | 4.0 | 4.4 | -74% |
| EE thread CPU | 9.6 | 7.8 | 6.9 | 7.4 | -17% (inside the spread) |
| VU1 programs (still run) | 7.4 | 5.9 | 5.2 | 5.9 | a cutover would remove most of it too |
| `gpu_busy` | 13.7 | 13.2 | 5.8 | 5.8 | -57% |
| wall | 22.4 | 19.5 | 14.5 | 15.4 | -29% |

With the VU1 programs also gone, the process would need about 13 ms of the 34 (High confidence: 18.6 minus the 5.5 of the programs).

**Limits.**
- The PC was busy (another project compiling; the watcher calls the run polluted, 543 of 580 samples). The CPU milliseconds are inflated
  and vary up to 19% between equal runs; the differences above are far larger. `gpu_busy` repeats within 4%. Repeat on a quiet PC.
- This is a ceiling. A native renderer adds its own cost on both processors, not measured here.
- The flare read-back still waits 4.2 ms per frame without any 3D. It is the largest item left on the GS thread, so the native path has to
  answer it another way (occlusion queries, `docs/COREGS3-PLAN.md`) before the wall time can fall as much as the CPU time.
- 5.8 ms of graphics time stay at 3x: the 2D, the HUD and the full-screen passes.
- The share of each part of the scene is in [COREGS3-COURSE-CUTOVER](COREGS3-COURSE-CUTOVER.md).

**Decision.** Go on: the 3D is about half of the processor work and more than half of the graphics work of the frame. The first proof is
the track, with its VU1 and GS work really off, measured against this table.
