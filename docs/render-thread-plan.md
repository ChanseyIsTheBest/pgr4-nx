# The render thread: the 24-hour plan and its results (pgr4-nx, 2026-12-05/06)

The user, 2026-12-05 ~13:00: "Work on this for 24 hours nonstop you have the console to use", on the render thread,
which limits the frame rate (Tokyo, the console: render thread ~41 ms a frame, GPU ~26 ms). The asks: both design
changes (per-draw work only for what changed; zero-copy vertex reads from guest memory), allocation pools, and the
caching table (vertex proofs, texture binding sets, shader constants, the pipeline key, the capture replay, render
targets / viewport / fixed-function). Universal (any XDK D3D game), pixel-identical.

## What was found first

- **Dirty tracking exists.** Each draw's capture carries the 64-byte chunks of the D3D device that changed and the
  float constant groups the game marked dirty (banjo_renut_snapshot_deltas); FastDrawLocked reads `chain.fields`
  (what changed), keeps host packets (answers by state), reuses the previous draw's pipeline (78 % of draws), spec
  answers (85 %) and texture binding sets. What is left is the cost of state that really changes per draw: in
  Tokyo, 95 % of the constant groups compared had changed (per-object matrices).
- **The cost is spread and mostly memory latency.** With the renderer built with debug info (BANJO_SWITCH_RENUT_DEBUG_INFO,
  the same code: FastDrawLocked at the same address and size), FastDrawLocked's samples by source line: no line
  above 2 %; PagesClean's 68 % on the card and serial loads; TextureMemoSlot's 53 % on one compare (the memo set's
  first touch); CapturePool::Give's 37 % on the capture's vector capacities.
- **Allocation is small on the render thread:** malloc/free 0.7 %, mutexes ~1 %; memmove 3.7 % (the copies into
  upload memory, the fetch copies above all).
- **Zero-copy does not remove the per-draw cost:** the Switch's GPU does not see the CPU's caches (data the game
  writes needs a cache clean, about a copy's cost), the copies of dynamic data stay (the GPU runs frames behind the
  game: double-buffered data would be overwritten before it is read), and the lookups and proofs remain.
- **The vertex proofs cannot be pushed** (invalidated at a kick instead of proven at a draw) and stay exact:
  PagesClean harvests the cards at the draw, which sees every write the game made before the draw call; a kick-time
  scan misses writes after it and before the draw.

## The benchmark

The console, Time Attack, Quebec (La Haute-Ville, the defaults), the car left on the line: the same frame for
minutes. Driven by sys-botbase from the HOME menu (scratchpad bench_ta.sh), the renut log and the CPU profile
fetched after. The figure: the render thread's busy ms a frame, 9 reports of 10 s from 20 s after the loading screen.
Baseline (f727bce2): 32.96 ms (GPU 26.73 ms, 28.5 fps, the 1 % low median 21.1 fps).

## The steps

| Step | What | Render thread | Change |
|---|---|---|---|
| base | f727bce2 | 32.96 ms | |
| b1 | constants pushed without the compare while it rarely pays (pgr4_push_constants_skip_compare); five per-draw switches latched inline (ultimate.h) | 31.47 ms | -1.49 ms (-4.5 %) |

## Not done, and why

- PGO + LTO (the largest universal lever: Blur's render thread 14.75 -> 11.56 us a draw once trained again; N&B 17.7 ->
  23.1 fps): asked of the user (the rule: PGO only when the user says).
