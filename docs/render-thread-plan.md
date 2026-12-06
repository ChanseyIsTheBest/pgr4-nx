# The render thread: the 24-hour plan and its results (pgr4-nx, 2026-12-05/06)

The user, 2026-12-05 ~13:00: "Work on this for 24 hours nonstop you have the console to use", on the render thread,
which limits the frame rate (Tokyo, the console: render thread ~41 ms a frame, GPU ~26 ms). The asks: both design
changes (per-draw work only for what changed; zero-copy vertex reads from guest memory), allocation pools, and the
caching table (vertex proofs, texture binding sets, shader constants, the pipeline key, the capture replay, render
targets / viewport / fixed-function). Universal (any XDK D3D game), pixel-identical.

Outcome: the code changes took the render thread about 6.5 % a draw (Quebec's start, 16.3-16.6 -> ~15.45 us) and about
2 ms a frame of waits; PGO + LTO, trained on a driven Tokyo race, took 39 % more a draw (15.22 -> 9.22 us driving in
Tokyo: render thread 39.1 -> 25.4 ms a frame, under the GPU's 27.5). See the last sections.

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
| b2 | (b1 and the capture pool's measure on the game thread) | 31.68 ms | no further change |

The in-run A/B (banjo_renut_ab_targets, 10 s on and 10 s off in turn, the race only): the render thread's us a draw,
the mean of the per-cycle differences over the cycles (batches 4 and 5 together where both ran a target).

**A caution on these targets.** They were numbered 300-308 at first, but ssasr-nx's GPU items already use 300-341
(and 401). An off half of 301, 302, 306 or 308 also switched off an item that is on by default
(ssasr_depth_slice_direct, ssasr_resolve_cleared_as_clear, ssasr_gpu_fetch_conversion_hi, a shader batch item):
those results measured two changes at once. 300, 303, 304, 305 and 307 collided only with items that are off by
default, so theirs stand. This port's targets are 460 and up now (300 is 460, and so on).

| A/B | What | Cycles | On - off | Kept |
|---|---|---|---|---|
| 300 (460) | constants pushed without the compare while it rarely pays | 5 | -1.2 % (spread 0.09 us) | yes |
| 301 | texture memo sets prefetched before the slots are looked up | 5 | +1.9 % (mixed with another item) | removed |
| 302 (462) | the capture's pool bytes measured on the game thread | 12 | +0.9 % (mixed with another item) | moved (below), measured again |
| 303 (463) | the mesh reproofs' copies and cards prefetched | 12 | -0.1 % | kept (no cost) |
| 304 (464) | fetch copies read inside a copy queued this kick | 12 | +0.5 % (the stationary car; Tokyo's copies 7.3 -> 1.9 MB a frame) | yes |
| 305 (465) | the index buffer header prefetched as the fast path starts | 7 | -0.4 % (spread 0.16 us) | kept (no cost) |
| 307 | the draw path's switches' lines prefetched as a draw starts | 12 | +1.2 % (spread 0.59 us) | removed |
| 462 | the capture's held / big / measured on the line the draw reads; KeepLocked given them | 12 | -0.5 % (spread 0.43 us) | yes (no cost) |
| 466 | the render ring: the next-item test for the prefetch relaxed, the slot after it prefetched | 12 | -1.3 % (spread 0.29 us) | yes |
| 468 | the draw trace: each draw prefetches what the draw at its place read a frame before | 12 | +3.6 % (spread 0.63 us) | removed |
| 469 | State().mutex kept across published locked draws (8 at most; let go before any wait) | 18 | -1.9 % (spread 0.32 us; the menu: -1.7 %) | yes |
| 470 | the mesh objects in sets of two entries | 19 + 18 | -0.8 %, then -1.7 % (spread 0.38-0.43 us) | yes |
| 471 | the bound fetches' stream sources from their slot's last source; their elements matched once a shader and declaration | 18 | +0.6 % (spread 0.52 us: noise) | kept (exact, no cost) |
| 472 | an eager kick's list ended and submitted by the command stage (no drain at each kick) | 30 | us a draw -0.1 % (the waits are not busy time); fps 29.56 against 29.20, at the game's 30 fps cap | yes |
| 473 | SMAA's blend-pass framebuffers kept for four target surfaces (no framebuffer destroyed a frame) | 31 (Tokyo) | drains 300 -> 1 a 10 s report, ~195 ms of waits -> ~0.5; us a draw +0.0 %; both halves at 30 fps | yes |
| 474 | FillTextures' first pass prefetches the slots' guest headers and epoch buckets | 13 | +0.3 % (spread 0.37 us) | removed |
| 475 | the render-state numbers of the last four contents looked at before the table | 11 | +0.2 % (spread 0.08 us) | removed |
| 476 | the draw trace: each draw notes the lines it reads first; a helper thread on the system core prefetches the next draws' (from a frame before) into the shared L2 | 16 (Tokyo, helper alone) + 31 (Quebec, notes and helper) | -1.9 % for the helper alone; +1.9 % (spread 0.16 us) with the notes counted | removed |
| 477 | the call-level prototype: the render-state words gathered and numbered on the game thread at capture; the render thread skips them while the number holds | 15 (Tokyo) | -0.1 % (spread 0.04 us) | removed (and it adds game-thread work) |

**472 broke the queue's one-thread rule, fixed in batch 16.** The render thread's swap-chain acquire at the present (dkQueueAcquireImage, a queue operation) waited only for the stage's last present; with 472 the worker could be submitting the frame's kick lists at that moment. Two threads on one DkQueue: a GPU fault in the menus once (batch 15; "the GPU faulted executing an earlier frame", then the stage's present aborted), and once nvservices itself went down (the console off the network until the user restarted it), within the first hour of 472. The acquire now waits for the stage's last kick submit too (WaitStagedKicksLocked).

472's own counters: the stage's drains ~899 a 10 s report with it off, ~302 with it on; the render thread's waits in
them ~650 ms against ~370 ms (about 1 ms a frame off the frame's path). The ~300 left (one a frame) are drains before
an object went (plume's destroy hook, on the render thread with the stage holding commands): which object, the next
build's counters say. With 466-472 the Quebec start runs at the game's 30 fps in both halves (27.8-28.5 fps before),
so from here the render thread's us a draw is the measure there, and a heavier scene (Tokyo) the frame rate's.

470's counters, a 10 s report each half: on, ~6,000 objects made and ~62,000 misses for ~506,000 answers; off,
~31,000 made and ~87,000 misses for ~462,000 answers (the misses left are mostly draws from ranges, dynamic streams).

From batch 9 on, the menus are driven by hand with a screenshot at each step (the script's fixed waits lost a press
twice and measured the Time Attack menu and the Arcade Challenge screen), then bench_measure.sh starts the race and
ab_agg.py --after takes the cycles from the race's start on.

The draw trace's own cost was 2.3 % of the render thread (its slots and prefetches), and its prefetches, a few dozen
lines a draw, many of them wrong, pushed useful lines out of the A57's 32 KB two-way L1: FillTextures went from
3.2 % to 8.2 % of the render thread with it on.

## Call-level translation and the idle core (the user's two choices, 2026-12-05/06)

- **Call-level (capture-time) translation** can only take what needs nothing the render thread owns. For the pipeline key that is the 20 render-state words and their number (477): -0.1 %. The rest of the key (the shaders' bool masks, the targets' host formats, the spec answers from the shared constants) and every other stage's answers (host textures, surfaces, copies) read the render thread's objects; moving them means the renderer's state on the game thread (a rewrite), and work on a thread that is the bottleneck in many games (the user: options that do not add game-thread work).
- **The idle core** (the system core, the command stage's, ~75 % idle): what can run there without the render thread waiting is prefetching. The helper (476) made the render thread's first loads L2 hits (-1.9 %), but the notes that tell it what to fetch cost the render thread more (+1.9 % net). Moving real work there (the kick's vertex conversions) changes when guest memory is read: not exact.

## Where the render thread goes now (batch 5's profile, functions classified)

| Kind | Share |
|---|---|
| Emulation of the 360's GPU and D3D (state translation, vertex caching and proofs, constants, textures, EDRAM, pipeline key) | ~71 % |
| Replaying the game thread's captures (ring, capture pool, device rebuild, locks) | ~11 % |
| What a native renderer does too (deko3d commands, binding, the draw call) | ~13 % |
| Copies and samples without a symbol | ~5 % |

The renderer's counters (a 10 s report, ~2,000 draws a frame): ~2,040 copies proven a frame, 0.3 % of them with a
written page; mesh objects answered 76 % of the draws, ~143 made again a frame (two live meshes on one entry of the
direct-mapped table put each other out: A/B 470 makes it two-way); 13 % of the draws from ranges, nearly all streams
written that frame (dynamic geometry).

Prefetches of per-draw data gave nothing: the lines they ask for come late anyway, or were coming. What the batch 5
profile showed instead (its ELF kept, so the lines are this build's): single loads of lines another core had just
written, or that the draw before had let go. 302's measure had moved Give's wait from the vectors' capacities to its
own flag, on the capture's last line, which the game thread had just written (1.3 % of the render thread on that
one load); the render ring's next-slot test, an acquire, held every later load of the current draw until the game
thread's line came over (1.3 %); the first load of each of ~10 switches the draw path reads (~3 % together).

## PGO + LTO (the user's choice, 2026-12-06)

The largest universal lever left (Blur's render thread 14.75 -> 11.56 us a draw once trained again; N&B 17.7 -> 23.1
fps). The user chose it on 2026-12-06 ("Do PGO+LTO"), asked for training in Tokyo, Time Attack, with the car driven
forward, and for the full instrumented LTO build ("that's fine just do as many jobs as possible") when it proved long.

**Result: the render thread 39 % cheaper a draw (15.22 -> 9.22 us) in a driven Tokyo race, 35 % a frame (39.1 -> 25.4
ms, now under the GPU's 27.5 ms), fps 23.7 -> 29.3 and the 1 % low 12.0 -> 17.7 (both with the drive's screenshot
stalls); the main game thread 22 % cheaper a frame too.** The profile is pgo-inplace/ (562 .gcda, the in-place form),
trained on 1b445b16's sources (15c5a135 changes only a tool and this file).

- **The build is long.** PGR4's whole-program LTO link has 508 partitions, 1.26 GB of GIMPLE: one of 183 MB (late in
  GCC's cost order, so cheap: data), 13 of about 12 MB (19 minutes each with 4 jobs, 50 with 14), 72 of 3-10 MB, the
  rest smaller. pgr3-nx's link took 12-14 minutes. With 14 LTRANS jobs (`BANJO_SWITCH_LTO_JOBS=14` in the folder's
  cache; the default 4 would take most of a day) the instrumented link took 74 minutes, the optimised one 25. The
  compile stage needs care too: 8 jobs at once ran out of memory on the hot shards (`banjo_hot_shard_*.cpp`, several
  GB each); the scratch script built every other object at 14 jobs, then the hot shards and the link at 4.
- **The training drive:** tools/pgr4_drive_minimap.py steers by the minimap (a screenshot a second; the route branch
  closest to straight ahead, blended with the same branch farther on; WRONG WAY turns it round; when the picture stops
  changing, a reverse at full lock toward the route). Blind steering pinned the default car on the start's hairpin;
  the Mini Cooper S (Class G) laps Tokyo's Shinjuku Kabukicho Loop at 15-65 mph. The first training session was not
  kept: after one lap the car stood 7 minutes against a barrier at a wide crossing (the near ring saw the road straight
  on, the bend came later); the kept one (out/console_logs/pgo/tokyo_train2) drove 10 minutes, 3.5 laps (3:21, 2:11, a
  session best), two short stops, after the menus and the loading.
- **The comparison:** the same drive in the same place, 7 minutes from the rolling start (the screenshots stall the
  game about 250 ms a second, so fps is low for both; us a draw is the measure), 41 reports of 10 s each:

| | HEAD everyday (1b445b16) | PGO + LTO |
|---|---|---|
| Render thread, us a draw | 15.22 | 9.22 (-39 %) |
| Render thread, ms a frame | 39.1 | 25.4 (-35 %) |
| GPU, ms a frame | 27.0 | 27.5 |
| fps / 1 % low | 23.7 / 12.0 | 29.3 / 17.7 |
| Draws a frame | ~2,570 | ~2,750 |
| Profile samples a frame: render thread / main game thread | 370 / 266 | 221 / 208 |

  The halves of each run differ by about 1.5 %; a first baseline run (an older driver, 5 minutes) gave 15.34 us. The
  render thread's split stays the same (FastDrawLocked 22 %, FillTextures 6 %, WholeGeometryTry 6 %,
  PushFloatConstants 6 %): every part got cheaper. The NRO is the everyday shader form (the shader table built in); a
  distributable one is `tools/build_switch_release.bat` with the same profile.
- **Train again after a change to the draw path** (docs/building.md): a function changed since the instrumented build
  keeps no profile. The instrumented folder (app/out/switch-pgo-gen) is kept for that.
