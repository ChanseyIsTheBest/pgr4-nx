# Removing emulation from the render thread: how much, and a plan (pgr4-nx, 2026-12-07)

The user, 2026-12-07: "How much emulation is removable from the render thread think big and come up with a plan
document", then "How confident are you on the plan any revisions now". This is the plan, revised the same day after
checking its weakest assumptions (section "Revisions"). Every figure comes from the user's St Petersburg race on the
PGO+LTO build (2026-12-06 14:33-14:36, out/console_logs/2026-12-06_user_run) unless it says otherwise; estimates are
marked as such.

## The answer in short

- **Today** the render thread spends **9.65 us a draw**, ~4,000 draws a frame in St Petersburg (5,100 in the heaviest
  windows): **38.5 ms a frame**, the frame-rate limit (19.5 fps). About **70 % of it is emulation** of the 360's GPU and
  D3D, 12 % hands the game thread's draws across, 9 % is what a native renderer does too, 9 % is libc's memcpy.
- **Removable, estimated: 35-55 % of the render thread** (central ~45 %), to **about 4.5-6.5 us a draw: 18-26 ms a
  frame** in that race. The first draft said 55-70 %; it counted the memcpy as removable (it is mostly copies of
  dynamic data that stay) and relied on two GPU-side ideas that cost GPU time this game does not have.
- **What is needed** for the game's 30 fps cap: the render thread under ~30 ms in the heaviest windows, about 5.9 us a
  draw at 5,100 draws (-39 %). That is inside the estimate, but the GPU is a limit too: 25-39 ms a frame in the race's
  windows (31.8 on average), so St Petersburg also needs GPU work to hold 30 fps.
- **Two ideas carry it,** neither adding work to the game threads (the user's rule), both exact:
  1. **Remember each draw's translation across frames and reuse it** ("draw packets"). Within a frame the fast path
     already reuses what did not change since the draw before; what is left is state that really differs between
     neighbouring draws but is the same as the same object's draw a frame earlier (89.6 % of texture slots answered by
     the slot's last value, all render states found by content, 99.8 % pipeline cache hits). First the translation's
     results, then the encoded deko3d commands themselves (`dkCmdBufBeginCaptureCmds` / `dkCmdBufReplayCmds`).
  2. **Let the MMU say what the game wrote** instead of store cards (read-only pages, one fault per page written). It
     replaces the per-draw proofs, and could take the card marks off every guest store on the game threads (14.0 G marks
     in PGR4's census run) in console builds.

## Where the render thread's time goes

The race's render-thread samples (2,183 over 9 reports, scratch rt_areas.py), each function put in one area by its
name; FastDrawLocked's own lines (22 % of the thread) split by its stages as measured line by line on batch 5 (pipeline
key 24 % of it, textures 19 %, native binding and draw 19 %, vertex fetch 9 %, render state 6 %, unknown lines 18 %
spread pro rata):

| Area | Share | us a draw | ms a frame | Mostly |
|---|---|---|---|---|
| Geometry: vertex and index data | 29.7 % | 2.86 | 11.4 | WholeGeometryTry 5.9 %, PagesClean 4.1 %, ConvertVertices 3.5 %, MeshObjectHit 3.3 %, BindStreams, RangeEntry, PrepareGeometry, vfetch in FastDrawLocked |
| Pipeline and render state | 13.1 % | 1.26 | 5.0 | the pipeline key from 360 state (FastDrawLocked), RenderStateIdLocked, ComputeViewport, shader specialisation words |
| Textures: fetch constants to host textures | 12.2 % | 1.18 | 4.7 | FillTextures 5.5 %, the fetch words in FastDrawLocked, ReadLevel, BindTextureLocked |
| Capture replay (the hand-over) | 11.5 % | 1.11 | 4.4 | the render loop 4.6 %, RunCaptureItem 2.8 %, DeviceForDraw 2.2 %, locks |
| libc memcpy, malloc/free | 9.7 % | 0.94 | 3.7 | memcpy 8.8 % (the samples the map shows without a symbol fall in libc_a-memcpy's text): copies of vertex and fetch data (478.6 MB of fetch copies in one 10 s window) |
| Native: binding and the draw call | 8.9 % | 0.86 | 3.4 | BindWholeStreams, BindTargets, the draw call, FastDrawLocked's binding lines |
| Float and shared constants | 6.3 % | 0.61 | 2.4 | PushFloatConstants 4.9 %, PushSharedConstants 1.1 % |
| Other emulation, targets, content hashing | 8.4 % | 0.83 | 3.3 | render-target bookkeeping, ContentHash64, texel-step words |

The steady state is the cost, not the hitches: the same split holds in the driven Tokyo run (9.22 us a draw: geometry
30.2 %, pipeline and state 13.9 %, textures 12.9 %, replay 11.2 %, native 8.7 %, constants 7.1 %). The counters say how
repetitive the work is: in the race's last window 607,763 of 607,975 draws took the fast path, 108,110 pipeline lookups
hit and 219 were made, 389,947 render states were all found by content (0 new), 89.6 % of texture slots were answered
by the slot's last value; 56 % of draws were answered by a resident mesh object (72 % of those after re-proving its
copies), 68 % drew from whole-buffer copies and 32 % from ranges (dynamic data, written each frame).

## The ideas

### 1. Draw packets: remember each draw's translation across frames (the largest)

**Today** each draw is translated from its state: the pipeline key from the 360's render state, the texture slots from
the fetch constants, the vertex streams from the fetch constants and stream sources, the viewport from the 360's
conventions; then the host commands are recorded and played by the stage. Within a frame the fast path already skips
what did not change since the draw before (the capture's change masks); the cost left is the state that differs from
the draw before. A racing game draws mostly the same objects every frame, so that state is nearly always the same as
the same object's draw a frame earlier: the caches show it (texture slots, render states, pipelines above), but each
cache is asked separately, a dozen lookups and compares a draw.

**The idea:** a draw packet is the remembered translation of a draw, found by one lookup.
- **The key:** the capture already gives, per draw, the 64-byte chunks of the D3D device that changed (2.1 a draw on
  average in this race). The render thread interns each changed chunk's content (a hash of 64 bytes, a table lookup) to
  a content id, and keeps a running key over the ids of the non-constant chunks a draw depends on (shaders, render
  state, fetch constants, stream and index sources), updated only for the chunks that changed: a few lookups a draw.
- **Level a, decision packets:** the packet holds the translation's results (the pipeline, the texture handles and
  sampler slots, the stream and index bindings, the targets, the viewport and scissor); a hit skips the translation
  and emits the same proxy commands as today. No change to the stage or deko3d.
- **Level b, recorded commands:** the packet also holds the draw's encoded deko3d words, captured once with
  `dkCmdBufBeginCaptureCmds` / `dkCmdBufEndCaptureCmds` and copied back with `dkCmdBufReplayCmds` (plume already uses
  `dkCmdBufReplayCmds` for single words). This takes the recording off both the render thread and the stage. Replaying
  words, not `dkCmdBufCallList`, avoids a GPU command-fetch entry per draw; plume's own record of what is bound has to
  be told what the words set.
- **Removes, on a hit:** most of pipeline and state (1.26 us), textures (1.18), the binding emulation inside geometry,
  the targets' bookkeeping, and with level b much of the native recording: an estimated 2.5-3.5 us of the 9.65.
- **Exact:** a packet is used only when every chunk it was built from has the same content id, and the resources it
  names (textures, meshes, targets) carry their own write generations (idea 2, or today's cards until then).
- **Game thread:** nothing new: the content ids are the render thread's own, from the capture's change masks.
- **Risks:** the hit rate across frames in heavy, changing scenes (phase 0 measures it); the cost of the key (interning
  and the running key must stay well under the ~2.5 us a hit saves); packet memory (a few hundred bytes each, thousands
  of them); invalidation when a resource is remade; for level b, plume's bound-state record after replayed words.

### 2. The MMU instead of store cards

**Today** every guest store outside the stack also zeroes its 4 KB page's card byte (`REX_CARD`, the copies' rule:
compare, load, maybe store), and the render thread proves its cached vertex and index copies by reading those cards at
each draw (PagesClean 4.1 %, part of WholeGeometryTry and MeshObjectHit, content hashing where there are no cards).
PGR4's census run counted 14.0 G card marks (docs/pgr4-near-exact.md, #38).

**The idea:** once a copy is made, its guest pages are made read-only (`svcSetProcessMemoryPermission`; the SDK already
does this for watched pages: sdk/src/core/guest_memory_switch.cpp, with unmapping as its fallback). The first store to
such a page faults; the handler moves the page's write generation, makes the page writable again and resumes the store.
A cached copy, mesh object or texture then proves itself by comparing one generation number. Pages that fault every
frame (dynamic data: the 32 % of draws from ranges) are marked dynamic and left writable; their draws keep the copy
path.

- **Removes on the render thread:** PagesClean, the proofs inside the geometry functions, the content hashing, the
  texture memo's per-frame checks: an estimated 0.6-1.0 us a draw.
- **Removes on the game threads (a bonus, console builds):** once nothing reads cards, the generated code can be built
  without them (`REX_STORE_CARDS_OFF`): every non-stack guest store gets cheaper on every game thread. The size is not
  known: phase 0 measures it.
- **Exact:** a store faults before it lands, so the generation moves before any later draw reads it: the same guarantee
  as the cards.
- **Risks:** whether Horizon allows permission changes on the guest views (the SDK tries once and falls back to
  unmapping, far too slow: 108,000 faults a second at ~9 us measured once); a fault costs ~9 us, so a page written often
  must stop being protected after its first faults; 4 KB pages shared between vertex data and game state; host code
  that writes guest memory (file reads, the CRT memcpy/memset hooks of port 339, the kernel emulation) faults too, so
  the handler must be safe on any thread, with locks held; every other reader of cards (port 448's index lists, port
  476's static linear textures in builds without cards) moves too; Ryujinx does not deliver data aborts to homebrew, so
  the cards stay as its fallback.

### 3. A leaner hand-over

**Today** every captured draw is one ring item: the render loop polls, dispatches and rebuilds the draw's device view
(RunCaptureItem, DeviceForDraw, the loop: 1.11 us a draw).

**The idea:** a draw that hits a packet needs its changed chunks (for the key) and its constants, not a rebuilt device
view: the rebuild only for misses. Items handed over in batches (the slots the game thread already fills up to its next
flush: nothing new on the game thread).

- **Removes:** an estimated 0.2-0.4 us a draw (the key needs the changed chunks, so less than the first draft said).
- **Risks:** small; the ring's exactness rules stay (render-thread-plan.md's A/B 466, 469).

### Demoted: work moved onto the GPU

The first draft had two ideas that move render-thread work to the GPU. This game's GPU is itself a limit (25-39 ms a
frame in the race's windows), so they wait until a scene shows GPU headroom, and each stays behind its key:
- **Dynamic vertex data unpacked in the vertex shader** (raw copies, the 360's vfetch in the shader): it saves only
  ConvertVertices (~0.3-0.5 us a draw), since the raw copies stay; it costs GPU time and doubles the vertex-shader
  variants (more of the first-visit compiles that already cause the race's 100-400 ms spikes).
- **Constants read where the capture put them:** the capture keeps them as delta chunks in heap vectors from a pool
  (queued.cpp's DrawCapture), not as a register file: making them GPU-visible means a ring with GPU lifetimes and a
  per-draw table of chunk addresses, plus an indirection in every constant read in the shaders, for at most 0.61 us.

### Considered and set aside

- **Translating at the D3D call on the game thread (DXVK-style):** moves the renderer's state and work onto the game
  thread, which the user does not want (it is the limit in many games; render-thread-plan.md, A/B 477).
- **A second render thread:** the race used ~89 % of cores 0-2 and ~96 % of core 3; there is little free CPU to spread
  onto. Removing work comes first (and frees core 1 for the game threads, which may run there).
- **Merging draws:** changes the game's draw order and blending; not exact in general.
- **Zero-copy dynamic vertex data:** the GPU runs frames behind the game, which rewrites these buffers after its own
  fences, and the Switch's GPU does not see the CPU's caches (render-thread-plan.md).
- **`dkCmdBufCallList` per draw:** a GPU command-fetch entry per call; replayed words (idea 1b) instead.

## The end state (estimates)

| Area | Today (us a draw) | After (us a draw) | What is left |
|---|---|---|---|
| Geometry | 2.86 | 1.3-1.8 | dynamic data (copies, conversion), misses, new meshes |
| Pipeline and render state | 1.26 | 0.2-0.4 | packet misses, the key |
| Textures | 1.18 | 0.2-0.4 | packet misses, new textures |
| Capture replay | 1.11 | 0.7-0.9 | the ring, the changed chunks for the key |
| libc memcpy, malloc/free | 0.94 | 0.8-0.9 | the copies of dynamic data |
| Native | 0.86 | 0.5-0.9 | replayed words (level b) or today's binds (level a) |
| Constants | 0.61 | 0.5-0.6 | unchanged (demoted) |
| Other, targets, hashing | 0.83 | 0.3-0.6 | target bookkeeping of misses |
| **Total** | **9.65** | **4.5-6.5** | |
| **St Petersburg, ms a frame (~4,000 draws)** | **38.5** | **18-26** | |

These assume packet hits for 85-95 % of draws in steady driving and that the MMU path is available. Without the MMU
path the total is about 0.8 us higher. Phase 0 measures both before anything is built.

## Confidence

| Item | Confidence | Why |
|---|---|---|
| Where the time goes | **High** | two runs (Tokyo, St Petersburg) agree within 1-2 points per area; the samples' unknowns are now attributed |
| Draw packets work (mechanism) | **High** | the inputs exist (the capture's change masks); deko3d has the capture and replay calls and plume already replays words |
| Draw packets' gain | **Medium** | the hit rate across frames and the key's cost are not measured yet; the caches' answers suggest a high rate in driving |
| The MMU's generations | **Low-medium** | whether Horizon allows it on the views is untested; fault storms on shared pages; many card readers to move |
| Cards off for the game threads | **Low** (size) | the 14.0 G marks are counted, their cost is not |
| The hand-over | **Medium** | small and well understood, but the key needs part of what it saves |
| The GPU-side ideas | **Low** net value here | GPU-limited game; demoted |
| The total (35-55 %) | **Medium-low** | rests on the packet hit rate; phase 0 turns it into a measurement |
| 30 fps in St Petersburg from this alone | **Low** | the GPU (25-39 ms) is a limit there too |

## The plan

Every step is measured the same way: in-run A/B (pgr4-nx's targets from 478; check
`grep -rnE "g_ab_off_plain [!=]= NNN"` first) in Quebec's start, the driven Tokyo run (tools/pgr4_drive_minimap.py,
7 minutes, us a draw) and a St Petersburg run for the heavy scene. The PGO profile is trained again after each step that
changes the draw path (docs/building.md), before judging it.

| Phase | What | Gate to go on | Estimated gain |
|---|---|---|---|
| 0. Measure (no behaviour change) | (a) a packet census: for each draw, the key as idea 1 builds it and the table looked up without using the answer: the hit rate by scene, and the key's and lookup's real cost (us a draw, census on against off, in-run A/B); (b) `svcSetProcessMemoryPermission` on a guest view on the console (one call, the SDK's own try); (c) the card marks' cost on the game threads (a build without them, a static scene, game-thread samples); (d) the GPU's time and headroom per scene | hit rate 80 % or more at a key cost well under 1 us | none |
| 1. Decision packets (level a) | the key, the packet table, the translation's results reused; resource generations from today's cards; the hit path small, the miss path out of line | us a draw down after a PGO retrain, pixels identical, FastDrawLocked's size checked | 20-30 % |
| 2. Recorded commands (level b) | captured deko3d words replayed for hits; plume's bound-state record updated | stage and render thread both down | 5-10 % more |
| 3. The MMU's generations | read-only pages, the fault handler, dynamic marking; cards kept and compared in a check build | phase 0(b) works; faults a second small; proofs gone; an hour's stress run on the console (races, menus, loads, saves) clean | 6-10 % more |
| 4. A leaner hand-over | rebuilds only for misses; batched items | | 2-4 % more |
| 5. Cards off in the generated code (console builds) | once nothing reads cards: a code generation without them | game-thread samples down | game threads: phase 0(c) says |
| Later, only with GPU headroom | dynamic vertex data in the shader; constants in place | the GPU's time within its budget in the scenes that matter | 3-6 % each, GPU cost to set against it |

Phase 1 is the core and comes first: it needs nothing from the others and carries most of the gain. Phase 3 is the
riskiest and is decided by phase 0(b). Each phase is its own commit series with its A/B. All of it lives in the
renderer and the SDK, not in PGR4's code; how far that makes it universal is the next section.

## How universal

The code is universal: nothing in it names PGR4. What a game gets from it is not the same everywhere.

| Idea | Runs for | What the gain depends on | Where it does less, or nothing |
|---|---|---|---|
| 1. Draw packets | every game on Renut | how much the game's draws repeat across frames | games whose scenes change a lot from frame to frame; UI-heavy scenes (Katamari's draws change nearly every field group, 87-88 %, katamari-notes.md: they can still repeat across frames); games whose draws come from recorded command buffers (N&B) need the packets in that replay path too; on the PC build level a works as is, level b would need Vulkan's equivalent |
| 2. The MMU's generations | console builds of every game | how the game lays out what it writes: vertex data sharing 4 KB pages with game state faults and turns dynamic | Ryujinx (no data aborts for homebrew): the cards stay as the fallback there, and the "cards off" code generation (phase 5) is for console-only builds; builds already without store cards (`BANJO_GEN_STORE_CARDS` off, which hash instead: usf4-nx hashed 11.3 GB every 10 s before port 476) gain more |
| 3. A leaner hand-over | every game on Renut | the draw count | none |
| The GPU-side ideas | every game on Renut | the GPU's headroom | GPU-bound games: a loss |

- **Which games gain most:** render-thread-bound games with thousands of draws and steady scenes: racing games, open
  cities (PGR3, PGR4, Blur). A game limited by its game threads or its GPU gets a cheaper render thread but little more
  fps, except through idea 2's game-thread side.
- **Which ports it does not reach:** ports drawing through a renderer of their own instead of Renut's D3D emulation
  (Mass Effect's native renderer, app/src/me/masseffect).
- **Where it belongs:** in the base (renut-ultimate), so every port on it takes it with a sync; built and measured here
  first, then handed to the base, as the base's process asks.
- **Phase 0 per game:** the packet hit rate and the card-mark cost are per-game numbers; they decide, game by game,
  which keys to turn on.

## Rules kept

- **Exact:** a packet is reused only when every chunk it was built from has the same content and every resource it names
  the same generation; GPU-side conversions (if ever) are checked against the CPU path they replace. Pixel-identical
  unless the user decides otherwise.
- **No new game-thread work:** the capture is unchanged; idea 2 can take work off the game threads.
- **Universal code, measured per game:** nothing PGR4-specific; each idea behind its own key, on by default only where
  the measurements say so.

## Revisions (2026-12-07, the same day)

The first draft, checked against the code and the profile:
- **The unattributed 9.7 % is libc's memcpy** (8.8 %; the map's unnamed text in libc_a-memcpy), copying vertex and fetch
  data. It was counted as mostly removable; the copies of dynamic data stay. The total came down from 55-70 % to
  35-55 %.
- **In-frame packets were mostly there already:** the fast path skips what did not change since the draw before. The gain
  is across frames, so phase 1 is now the cross-frame table, keyed by content ids.
- **`dkCmdBufCallList` per draw replaced by replayed words** (`dkCmdBufBeginCaptureCmds` / `dkCmdBufReplayCmds`): no
  GPU command-fetch entry per draw, and plume already uses the replay call.
- **Constants in place demoted:** the capture holds them as delta chunks in pooled heap vectors, not a register file;
  the design is much larger than drafted for at most 0.61 us a draw, and it costs GPU time.
- **Vertex unpacking in the shader demoted:** the raw copies stay, so it saves only the conversion, at a GPU cost and
  more shader variants, in a game whose GPU is a limit.
- **The target set by the game, not by the floor:** 30 fps needs the render thread under ~30 ms in the heaviest windows
  (about 5.9 us a draw at 5,100 draws), and the GPU under it too.

## Part 2: the other half (the user, 2026-12-07: "What about the other 50% of emulation can you come up with a plan for that other half")

Part 1 (ideas 1-3) takes an estimated 44-63 % of the emulation out (6.74 -> 2.5-3.8 us a draw). What it leaves:

| Left after part 1 | us a draw | What it is |
|---|---|---|
| Geometry | 1.3-1.8 | the 32 % of draws from ranges (data the game writes every frame): the range cache's lookups, proofs and hashing, the conversion to host formats; packet misses; new meshes |
| Constants | 0.5-0.6 | PushFloatConstants' bookkeeping (which registers the GPU's copy of the register file already holds) and the reads of what the capture just wrote; the pushes themselves are only the changed registers (~125 bytes a draw) |
| Other, targets, hashing | 0.3-0.6 | render-target bookkeeping per draw (the EDRAM model: RrNoteDrawWrite, GetHostSurfaceLocked), misses |
| Pipeline and state, textures | 0.4-0.8 | packet misses, the packet key |

The ideas for it, in the order of their likely gain:

### 4. A fast lane for dynamic data (geometry)

**Today** a vertex or index stream the game rewrites every frame goes through the same copy cache as static data: a
range lookup (RangeEntry, WholeGeometryTry), a proof that never passes for long (the data changed), hashing where there
are no cards, then a conversion to host formats (ConvertVertices) into a new copy, the cache entry and its bookkeeping.

**The idea:** a stream known to change every frame (the MMU's faults, or today's cards: written since the last frame,
frame after frame) is taken off the cache: its used range (from the draw's indices) is copied raw into the frame's
upload ring and bound, with no lookup, proof, hash or cache entry. The conversion goes to the vertex shader (byte swap
and unpack, the 360's vfetch) where the GPU has time, or to a converter specialised for the stream's layout (built once
per layout: one tight loop instead of the per-element switch) where it has not. The raw copy stays: the GPU runs frames
behind the game, which rewrites these buffers, so they must be copied at the draw.

- **Removes:** the cache machinery and (with the shader form) the conversion for a third of the draws: an estimated
  0.5-0.8 us a draw on average.
- **Exact:** the same bytes, copied at the same point; the shader's unpack checked format by format against
  ConvertVertices, which stays as the fallback.
- **Lessons applied:** it removes per-draw bookkeeping instead of adding it; the shader form is a GPU cost, kept behind
  its key and measured against the GPU's time per scene (St Petersburg has little).

### 5. Constants bound by group, not pushed

**Today** the GPU keeps a copy of the 360's register file in one constant buffer (plume's slot 5), and
PushFloatConstants pushes the registers the shader reads that it does not hold yet (95 % of the groups compared had
changed in Tokyo: per-object matrices). The render thread reads the capture's freshly written constant lines (the
coherence misses of lesson 2) and keeps the bookkeeping of what the buffer holds.

**The idea:** the capture's copy of the changed constant groups goes into a GPU-visible ring instead of its pooled heap
vectors (the same copy, another destination), with the ring kept for the frames in flight and cleaned by the ring
cleaner like upload memory. A group of 16 registers is 256 bytes, deko3d's uniform-buffer alignment, and a stage has 16
uniform-buffer slots (3 and 5 taken): the render thread binds each group the shader reads at its address in the ring,
and never reads the constants. Shaders that index the register file (707 of 2,631 draws in one earlier window) or read
more groups than there are free slots keep today's push.

- **Removes:** most of the 0.5-0.6 us: an estimated 0.3-0.4 us a draw.
- **Exact:** the same bytes; the byte order is put right by the capture's copy (a byte-reversing copy, if it costs the
  game thread nothing measurable) or in the shader (a GPU cost).
- **Lessons applied:** the capture does no new work (its copy moves); if the byte reversal shows in the game thread's
  samples, the shader does it instead (lesson 3: nothing onto the game thread).
- **Risks:** a capture change (its pool and lifetimes); a shader-translator change (constants read by group); the
  uniform-buffer slots.

### 6. Fewer misses

What a packet table cannot answer is new: an object seen for the first time this run, a resource remade, a state not
seen before. Three ways to make that rarer:
- **Packets that survive a resource being remade** (a texture or mesh created again at the same address and format):
  the packet's handle is patched, not the packet rebuilt.
- **A packet list kept across sessions,** like the pipeline list (pipeline_list.bin): the keys and translations of the
  last sessions warmed at the loading screen. It also takes the first-visit pipeline building (the race's 100-400 ms
  spikes) off the race.
- **Keys that leave out what does not matter for the translation** (a fetch constant's bits a shader does not sample,
  render-state words a pipeline does not use), so that a change there is not a miss.

- **Removes:** an estimated 0.2-0.4 us a draw (misses from ~10 % of draws to ~5 % in steady driving).
- **Lessons applied:** the work is on the miss path, out of line; the hit path does not grow.

### 7. Render targets by pass, not by draw

**Today** each draw notes its writes to its targets and looks its surfaces up (RrNoteDrawWrite, GetHostSurfaceLocked,
the target words) for the EDRAM model's resolves and hand-overs.

**The idea:** the targets change only between passes; their state is taken when they change and the draws in between
inherit it (a pass's draw count instead of a note per draw).

- **Removes:** an estimated 0.1-0.2 us a draw.

### What stays (the emulation's floor)

- **The raw copies of dynamic data** (the GPU runs frames behind the game, and the game rewrites its buffers): the
  memcpy, about 0.8 us a draw in this race.
- **The packet key and the hand-over:** the price of the capture design.
- **Misses:** content the game has not drawn before.
- **The conversions where the GPU has no time,** and constants for shaders that index the register file.

### The two parts together (estimates)

| | Today | After part 1 | After part 2 |
|---|---|---|---|
| Emulation, us a draw | 6.74 | 2.5-3.8 | 0.7-2.7 (about 1.7) |
| Emulation taken out | | 44-63 % | 60-90 % (about 75 %) |
| The render thread, us a draw | 9.65 | 4.5-6.5 | 2.7-5.4 |
| St Petersburg, ms a frame (~4,000 draws) | 38.5 | 18-26 | 11-22 |

Part 2 takes out an estimated 1.1-1.8 us a draw more; the ranges are wide because both parts rest on the packet hit
rate and on how much GPU time the shader forms may take.

Part 2's phases come after part 1's (they build on the packets and the generations) and follow the same rules: each its
key and in-run A/B, the PGO profile retrained before judging, FastDrawLocked's size watched:

| Phase | What | Gate | Estimated gain (of today's 9.65 us) |
|---|---|---|---|
| 6. Dynamic fast lane, CPU form | dynamic streams off the cache, raw copies, layout-specialised converters | us a draw down; identical pixels | 4-6 % |
| 7. Dynamic fast lane, shader form | the vertex shader unpacks; per scene where the GPU has time | GPU time within its budget | 1-3 % more |
| 8. Targets by pass | target state at target changes | | 1-2 % |
| 9. Fewer misses | patched packets, the session packet list, narrower keys | miss rate down | 2-4 % |
| 10. Constants by group | the capture's ring, group binds, the shader change | game-thread samples unchanged; GPU time within budget | 3-4 % |

**Confidence:** lower than part 1's. The fast lane (phase 6) is well understood (medium); the shader forms and the
constants by group change the shader translator and the capture (low-medium), and both trade render-thread time for GPU
time in a game whose GPU is a limit; the miss reductions depend on what the misses turn out to be (phase 0's census
records why each miss missed).

## Lessons from earlier attempts (the user, 2026-12-07: "Review our previous failings removing emulation")

What was tried before, from render-thread-plan.md's A/B table and the base's records (ultimate-fixes.md):

| Attempt | Result | Why it failed |
|---|---|---|
| The 24 h task's three design changes (dirty tracking, zero-copy vertex reads, allocation pools) | none built | dirty tracking already existed (the capture's change masks); zero-copy cannot be exact (the GPU runs frames behind the game and does not see the CPU's caches); allocation was 0.7 % of the render thread |
| Prefetching: texture memo sets (301), the draw path's switches (307), the draw trace (468), FillTextures' headers (474) | +1.9 %, +1.2 %, +3.6 %, +0.3 %: all slower, all removed | the misses are lines another core just wrote (the capture), which arrive late whatever is asked; the prefetches' own work and their wrong lines evicted useful ones from the A57's 32 KB two-way L1 (FillTextures 3.2 -> 8.2 % with the trace on) |
| Bookkeeping to skip work: the last four render-state numbers (475), the draw trace's notes and helper (476), the call-level prototype (477) | +0.2 %, +1.9 % net, -0.1 % (and game-thread work): removed | the notes and checks cost as much as what they let the render thread skip; the call-level split could move only the 20 render-state words |
| A helper on the idle core (476's helper) | -1.9 % alone, lost to the notes it needed | the core is not idle in a race (~96 % busy with the OS and audio), and feeding it costs the render thread |
| Batches measured with colliding A/B numbers (300-308 against ssasr-nx's 300-341) | batches 4-7 mixed two changes in some off halves | the numbers were not checked against the base's |
| 472 (the stage submits the kick lists) | a GPU fault, then nvservices down (the console off the network) | two threads on one deko3d queue at the present; fixed (WaitStagedKicksLocked) |
| The base's full render-thread batch (2026-11-20d) | withdrawn: slower in N&B | replaced by a lean batch of fewer, measured items |
| The base's accumulated build against renut-nx 1.0.2 (N&B) | 9.22 against 7.29 us a draw | features, switches and checks added to the hot path; LTO+PGO cloned FillTextures, PushFloatConstants and Replay into FastDrawLocked, which grew from 22 to 42 KB against the A57's 48 KB instruction cache (port 238: noclone) |
| A stale PGO profile | 13 % slower (N&B, 17.7 against 20.8 fps) | functions changed since the training keep no profile |
| This plan's first draft | 55-70 % estimated, 35-55 % after checking | it counted memcpy as removable, proposed in-frame reuse that existed, and moved work to a GPU that is a limit |

What carried the gains instead: PGO+LTO (-39 % a draw in a driven Tokyo race) and a few exact structural items with no
per-draw cost (469 the lock held across draws, 470 two-way mesh objects, 472 the stage's submits, 473 SMAA's
framebuffers). The 24 h of render-thread code changes together came to about -6.5 % a draw.

The patterns, and what they change in this plan:

1. **Per-draw bookkeeping must cost less than it saves, on a tiny cache.** The A57 has a 32 KB two-way data L1 and a
   48 KB instruction cache; FastDrawLocked alone is tens of KB. Draw packets add a key (interning changed chunks), a
   table lookup (likely an L2 or memory miss a draw) and replayed words. So phase 0 measures the key's real cost on the
   console (a census build that computes the key and looks it up without using it, its us a draw against off), not
   only the hit rate; the hit path is kept small and the miss path (today's translation) out of line, and the packet
   table sized for the L2 (2 MB, shared).
2. **The misses are coherence misses, not distance.** Work that reads what the game thread just wrote pays the same
   latency whatever reads it first. Packets help because a hit reads less of it (the changed chunks only), not because
   it reads it sooner; no prefetching in this plan.
3. **Do not move work to another thread to save it.** The game threads are off limits and full, core 3 is full; every
   idea here removes work on the render thread itself.
4. **The hot path grows by accretion.** Every key read in the draw path is latched once a frame (as b1 did); the
   census code of phase 0 is compiled out of the shipped build; FastDrawLocked's size is checked after each phase
   (the 22 -> 42 KB lesson), with noclone where LTO+PGO duplicate a function.
5. **Concurrency changes break the console.** Idea 2's fault handler runs on any thread, possibly with locks held: before
   any key is on by default it gets a stress run (a race of an hour, the menus, the loads and saves) on the console,
   besides the A/B.
6. **Measure clean.** A/B numbers from 478 checked against every user of `g_ab_off_plain`; us a draw, not fps, where the
   game's 30 fps cap hides gains; the PGO profile trained again before judging a phase; the same drive tool and
   scene for both halves; two runs before calling a change of under 2 % (the halves of one run differ by ~1.5 %).
7. **Estimates are checked against the code before they are written down** (the first draft's lesson), and each phase
   has its gate: a phase that does not pay is taken out, as 468 and 476 were.

## What this does not touch

The GPU (25-39 ms a frame in St Petersburg, a limit of its own there), the game threads' own code (PGO's smaller gain
there: docs/render-thread-plan.md), the first-visit shader and pipeline building (the race's 100-400 ms spikes: a
load-time prebuild from the pipeline list would be its own plan), and the game's synchronous save (1.4 s).

## Implementation log

The user, 2026-12-07: "Please work on part 1 and part 2 of the implementation ... focus on removing/skipping emulation
and not avoiding it"; then "Work independently for 24 hours" and "all builds until i say so should have no pgo or lto".
So every A/B below compares everyday builds (app/out/switch: no PGO, no LTO), not PGO-trained ones as rule 6 said.

### Part 1, level a: host packets for PGR4's draws (`pgr4_immediate_packet_keys`, A/B 478)

- **What was there:** level a's decision packets exist already, as the base's host packets (banjo-nx 2026-10-28,
  `banjo_renut_host_packets`, render/draw.cpp `HostPacket`): one key gives a draw the shaders' records and host shaders,
  the declaration and strides, the targets, the depth-only answer and texture mask, the bools and alpha test, the
  viewport and the render-state words and their number. N&B measured them neutral on the console (A/B 65: -0.54 /
  +0.45 ms; the 8,192-entry table's misses in L2).
- **What PGR4 lacked:** the keys. Only the recording threads made them, for recorded command buffers
  (guest/command_buffers.cpp `PacketKeyOf`), and every PGR4 draw is immediate: `ChainHint::packet_key` was always 0, so
  no PGR4 draw ever took or made a packet.
- **Now:** the render thread keeps the key of the chain's immediate draws a delta at a time (backend/queued.cpp
  `UpdateImmediatePacketKey`): each changed chunk among the key's device words (the same fields as the recorded key's:
  shaders, declaration, targets, view packets, bools, destination, 0x29C0, predication) is hashed again from its masked
  words and swapped into the key; the primitive, indexed and tessellation bits are mixed in at the draw. A whole
  snapshot rebuilds it. With `banjo_renut_snapshot_deltas_verify` the kept key is compared with one made from every chunk
  at each delta.
- **Ryujinx, run pk1** (600 s: the menus and St Petersburg's race): 22.6 M packet hits, 1.39 M misses (94.2 %), 1
  stale; the race's captures as before. **Correction (14:35):** the checks were not on in that run. The test toml's
  verify keys had been appended after its last table (`[input_p2]`), where the cvar loader does not read them, so the
  commit's "all verifies on, no differences" is wrong; only `banjo_renut_host_packets` (replaced in place) took effect.
  The checks are run again below (run vf1), with two more under the verify: a packet's shaders and targets against the
  lookups they stand for, and a count of the kept keys checked.
- **Ryujinx, runs vf1 and vf2** (600 s each, the menus and St Petersburg's race; with the toml's keys at its top level:
  fast-draw verify, snapshot-deltas verify, store-cards verify, whole-buffers verify, 479-482 on): the kept packet keys
  checked against a full recompute 8.2 M and 14.5 M times, 0 differ; packets' shaders and targets checked 4.4 M and
  8.1 M times, 0 differ; 0 copies changed under clean cards in 109 windows; no whole-buffer difference. The only
  warnings (4 a run) are the pipeline verify's "first byte 472 of 472": byte-identical keys whose pipeline object was
  swapped meanwhile (a provisional pipeline and its compiled one), the pipeline cache's, not the packets'.
- **Still off by default:** `banjo_renut_host_packets` stays false in pgr4_switch_defaults.toml until the console's A/B
  says it pays (478's off half: no keys, so no packets; 65's off half: keys made, packets not taken). Gate: us a draw in
  driven Tokyo and St Petersburg, two runs each.

### Part 1, idea 2 (the MMU): phase 0(b) answered from the logs already there

The SDK tries `svcSetProcessMemoryPermission` once, on the first guest page it watches (sdk/src/core/
guest_memory_switch.cpp `ProtectWithPermissions`), and its perf line reports the outcome (sdk/src/ui/switch_perf.cpp:
"watching: ..."). Every such line in pgr4-nx's console logs, 2,647 of them over every run kept in out/console_logs,
says "watching: unmapping (every read faults)": Horizon refuses permission changes on the guest views (mapped with
svcMapProcessMemory). Idea 2 as designed needs exactly that, and its fallback, unmapping, makes reads fault too (~9 us
each). **Idea 2 is shelved**: the store cards stay. Only a different way of mapping the views (the shadow's
svcMapProcessCodeMemory, which does allow permission changes) could reopen it, an SDK change with its own risks.

### Part 2, the dynamic data: what the console's logs say

The driven races' 10 s lines (Tokyo, b20, and the user's St Petersburg run of 2026-12-06) show the geometry's half of
the emulation is mostly one thing:
- **55-63 % of the draws take the ranges because their whole stream was "written lately"** (Tokyo 472k of 772k a
  10 s; St Petersburg 432k of 813k), and the same number of ranges are **drawn without a cache entry** (466k; 432k),
  converted afresh at every draw. The stream cache holds only 2-4k entries meanwhile, so the keys repeat: the draws keep
  their offsets, and their bytes change.
- That matches pgr4_fetch_copy_contained's census (2026-12-05): PGR4 draws most of its race scene from one big vertex
  buffer (~2.5 MB) that it writes again every frame, each draw's fetch constant starting at the draw's own offset and
  running to the buffer's end. A range of it is marked changing after three kicks of new bytes (ForgetChangingRanges)
  and gets no entry again; the whole key (the draw's offset to the buffer's end) is refused at every look.
- In Ryujinx the race stands still (the input script's car is on a barrier): almost none of these draws there. The
  dynamic buffer is written while the car drives, so these numbers come from the console only.

The conversion of bytes that really change is the floor (the GPU runs frames behind the game); what can go is the
bookkeeping around it.

### Part 2, phase 6's CPU steps (A/B 479-482, all exact, on by default)

- **`pgr4_whole_recheck_once` (A/B 479):** a whole range found written in a kick interval is not read again in that
  interval: it cannot be due a copy before kWholeStableFlushes more kicks whatever its cards say, so the answer and
  'seen' are what the read would have left (the fetch cache's FetchPoolEntry::looked rule, for the whole streams and
  indices). A card written since is harvested by the next reader instead: a later serial, never an earlier one, and
  every hash's caller reads its range's cards first. Ryujinx's menus: 64,681 reads of 3.45 M pages skipped in one 10 s.
- **`pgr4_whole_written_backoff` (A/B 480):** a whole stream refused for written pages at 4 looks in a row (on
  different frames) is not looked at again for 8 frames, doubling at each further refusal up to 128 (~4 s); its draws
  take the ranges meanwhile, as when refused. The rule is stream_cache_math.h's WrittenBackoffFrames (tested in
  tools/tests/stream_cache_math_test.cpp), the wait RefusedRecently's window: sasrt-nx's 300-frame overlap memo for
  written streams. Each skipped look is a PagesClean of up to ~600 pages (the draw's offset to the buffer's end).
- **`pgr4_range_changing_first` (A/B 481):** a range marked changing has no entry while the mark holds (SeenBefore makes
  none), so it is not looked up in the stream map (an unordered_map find that missed at every such draw). The memo's
  own slot is still asked first, so a range with an entry reads no sightings line it did not read before.
- **`pgr4_whole_dynamic_buffers` (A/B 482):** the rewritten buffer's draws are bound by fetch constants that all end at
  the buffer's end. Once a stream ending there is met in its written wait (480), the draws whose streams end at the same
  place take the ranges for 8 frames without trying the whole buffers at all (no index buffer header read, no mesh
  probe, no mesh object lookup, no stream keys: what each of them still paid to reach its wait); then one frame the
  whole way, whose waits note the
  buffer again. A static draw pays a compare of its streams' fetch words against at most four ends, and only while one
  was noted in the last 8 frames.
- **What they skip in Ryujinx** (run dyn1, 10 minutes, 14.9 M draws, mostly the menus' 3D scene; the race stands
  still): 3.81 M range draws without an entry, 3.76 M of them (98.7 %) with a changing mark, each a map lookup 481 left
  out; 3.79 M whole-range reads in a written stream's wait (480), 200 M pages of cards not read; 479 another 30k reads
  (alone, in run rc1, it had skipped 3.7 M reads of 197 M pages: 480 now takes most of them first).
- **`pgr4_range_census` (off; a measurement):** for the ranges drawn without an entry, why (an empty sightings slot,
  another range's, a changing mark, a sighting in this frame), whether their buffer was drawn the frame before at the
  same offset, and, for the ones converted afresh (no queued conversion of the same key taken), where their bytes were
  met before (this kick or an earlier one at the same address, this frame at another address, an earlier frame at the
  same address or another) or new: a per-frame ring of the same content could take converted copies by content; new
  bytes cannot.
- **The census in Ryujinx** (run vf2, the menus' 3D scene, 10 s windows): 103k-231k ranges drawn without an entry,
  99 % of them with a changing mark, their buffer address almost never drawn the frame before (the draws move in the
  buffer every frame). Only 19-28k of them are converted: the rest take the conversion another draw of the same range
  queued in the same kick (FindQueuedStream; ~11 draws a range there). Of those converted, 95 % are new bytes (18-28k,
  83-221 MB a 10 s); bytes met before, anywhere, are under 2k. **So no cache by content:** what is converted is new,
  the floor of dynamic data. What could go is the bookkeeping around it, which 480-482 take. The console's driven race
  is still to be counted (the game may write its buffer otherwise while driving).

### Fields marked changed by a neighbour in their chunk (A/B 483, 484; exact, on by default)

The chain marks a field changed when any 64-byte chunk of it changed, and two chunks mix a field that rarely changes
with words that change at nearly every draw, so the fast path made answers again that had not changed:
- **`pgr4_texture_slot_chunks` (A/B 483):** texture slots 24-25's chunk (device 0x6C0-0x6FF) also holds the first
  vertex fetch constants (0x6F0-); PGR4's rewritten buffer moves its fetch constant at every draw, so each such draw
  filled its textures again (FillTextures, 5.5-5.9 % of the render thread); and slots 0-1's texture words share their
  chunk (0x30C0-0x30FF) with the stream sources and strides, new at every change of vertex buffer. Now the texture
  fields count only when a chunk of a slot the draw samples changed (a table of each slot's fetch-constant and
  texture-word chunks, made at compile time), and then only when the sampled slots' bytes (24 fetch bytes and the
  texture word each) differ from those the last fill read (kept with it); otherwise the kept path proves each sampled
  slot's guest header, as for a draw whose texture fields did not change at all. Ryujinx's menus (vf4, chunks alone):
  ~5 % of the draws; the driven race should show many more.
- **`pgr4_fast_target_words` (A/B 484):** the target words' chunk (0x3080-0x30BF) also holds the index buffer word
  and the first stream words, new at nearly every draw, so the fast path gathered its targets again and made the
  answers that hang on them again (render-state number, bools, viewport, BindTargets' test) at nearly every draw. The
  full path's targets reuse already compared the five words themselves (banjo-nx 2026-10-26: "the first emulator
  check reused 6-10 % of the targets"); the fast path now does too, against the words its kept targets were taken
  with. Under the fast-draw verify, targets kept this way are compared with a fresh gather.
- **`pgr4_chain_word_fields` (A/B 485), the general form:** at the replay (queued.cpp DeviceForDraw) each changed
  chunk's new bytes are compared with the device copy's before they are copied over it, and only the fields of the
  words that differ are marked (a compile-time table of each chunk's words by field). That narrows every mixed chunk
  at once, for every consumer of the chain's fields (the fast path and DrawStateLocked's reuses), at a 16-word compare
  a changed chunk (1.5 a draw). 483 still narrows within a field (by sampled slot) and 484 is then mostly redundant;
  the console's A/B says whether to keep them.
- **Tried and not taken: `banjo_renut_deferred_chain` for PGR4.** The Begin*Vertices draws (St Petersburg: 45k a 10 s,
  5.5 % of the draws) are whole device copies outside the chain, so they and the chain's next draw get every field
  marked. PGR4 draws on one device from one thread, the case the option's hang (N&B: two devices, two threads) did not
  cover, so it was tried (Ryujinx run dc1, the snapshot-deltas verify on): the rebuilt device differed from the device
  at +12191 (0x2F9F, the private tail: 02 rebuilt, 01 at the capture) on delta draws. Not exact: it stays off. 483 and
  484 still narrow those draws' textures and targets by their bytes.

### What is left, read against the code (2026-12-07 afternoon)

Before the console's numbers, each remaining area of the Tokyo profile (b20, everyday build) was read line by line for a
skip that is exact and needs no shader or plume change:
- **Textures (FillTextures 5.9 %, TextureMemoSlot 1.1 %):** 96 % of slots are answered by the slot's last answer; the
  time is the per-slot proof that the texture's guest header is unchanged (a guest line read a slot), memory latency.
  A packet cannot hold it (the fetch constants are not in the packet's words).
- **Spec answers:** made for 24 % of the draws at ~0.15 us each: a multi-entry keep would save about 0.3 % of the
  thread. Not done.
- **Viewport, targets, EDRAM notes (SetViewport 1.2 %, BindTargets 1.8 %, the notes ~1 %):** already compares that
  emit nothing when nothing changed, or early-outs; their time is g_bound's and the surfaces' lines. Idea 7 would save
  about 1 %.
- **The hand-over (Run 3.4 %, DeviceForDraw 2.4 %, RunCaptureItem 1.3 %, Give 1.2 %):** the ring's cross-core lines
  and prefetches; Give's batching was done on 2026-12-05.
- **Constants (PushFloatConstants 6.3 %):** incremental bookkeeping of the GPU's copy of the register file; only idea 5
  removes it, a shader-translator change (constants read by group) with more uniform-buffer binds a draw.
- **Copies of dynamic data (memcpy 4.4-8.8 %, ConvertVertices 1-3.5 %):** the floor (new bytes; see the census).
- **Level b (recorded commands):** the commands that are the same draw to draw (pipeline, viewport, targets, layout)
  are already not emitted when unchanged (g_bound's compares); what a draw emits is mostly what changes per draw
  (vertex buffer addresses of dynamic data, pushed constants, the draw's counts), which replayed words cannot hold.
  The St Petersburg window counted 5.7 commands a draw. Level b would save little and is not started.

So the exact, contained skips are the ones taken (478-482); what remains is either the floor or a larger change
(idea 5, level b) whose worth the console's A/B of 478-482 should decide first.

### The big redesigns (the user, 2026-12-07 ~16:50: "Dont skip big redesigns please")

Taken on rather than set aside, each read against the code first:
- **Idea 5, constants by group, in its CPU form (`pgr4_constants_by_group`, A/B 486).** The shaders read one
  `float4 g_CArr[256]` buffer a stage (XenosRecomp, precompiled), so the translator form (a uniform buffer a group) means
  regenerating every shader, more binds a draw, and the capture's groups in GPU memory: either a second game-thread copy
  or the render thread's copy all the same. The CPU form keeps the one buffer and replaces its model: instead of what
  each register holds and its bytes (valid, gpu_valid, literal_regs, lit_owner, the compares and their rate), two masks
  a stage, the groups whose pushed bytes may not be the device's (written since their push; all after another replay's
  draw; another shader's literal groups) and the current shader's literal groups. A draw pushes (pending & the groups
  its shader reads) and its literal runs when they are not the buffer's or were just written over; no compare, no kept
  bytes (one copy of a pushed group instead of two). The push-constants verify checks every register a shader reads
  against a copy kept for it. In-run A/B 486 resets both models at each switch.
- **Idea 3, the hand-over in batches: already built, by ssasr-nx's thread batch** (`ssasr_submit_worker`,
  `ssasr_draw_runs`, off by default: checked in ssasr-nx only, and Katamari's PC renderer presented no frame with the
  runs on). A submit worker (core 2) finishes the staged captures off the game thread and hands the render thread up to
  six draws a ring slot. For PGR4 it is a validation, not a build: Ryujinx run sw1 (with 486 and the verifies) sent 6.9 M
  captures in 1.17 M runs (5.9 draws a slot: 4.4 times fewer ring items for the render thread). Its cost is a fourth
  busy thread on core 2, which the game's threads share: only the console can price that (two runs, the keys are read
  at start). Run sw2 added the setter log (`ssasr_setter_log`, the setters' chunks rebuilt from logged entries): 10.7 M
  captures in 1.81 M runs, ~700k chunks a 10 s rebuilt from ~1.8 M entries (under 1,000 draws overflowed the log), and
  every verify clean (the old "first byte 472" pipeline notes only).
- **Idea 2, the MMU: blocked by the OS, not by its size.** A guest page is seen through up to four views; only one
  alias of a backing chunk can be code memory (the shadow), where Horizon allows permission changes, and the views the
  game writes through cannot be made read-only. No layout of the views gets every write to fault.
- **Level b, recorded commands: low value by what the stream holds.** The render thread records cheap proxy commands;
  their deko3d encoding is the command stage's, on core 3. The commands that repeat are already not emitted when
  unchanged; replayed words would relieve core 3, not the render thread, which is the limit.
- **Phase 7, the shader form of the dynamic fast lane: real, and the largest left.** XenosRecomp already decodes vertex
  data in the shader for fetches by computed address (vfetchMemory, the run-time format decode), and PGR4's rewritten
  buffer already goes to the GPU raw at each kick (the fetch copies). Reading the stream inputs of its draws from that
  raw copy would take their conversions and fills off the render thread. It needs a specialised form of every vertex
  shader (the SPIR-V cache, the Switch tables and the deko3d GLSL package rebuilt, every shader compiled again on the
  console) and a format-by-format check that the shader's decode matches the vertex fetch's; its GPU cost decides it in
  St Petersburg, where the GPU is the limit. Sized next by a census of which shaders and formats draw the converted
  ranges.
- **The census (pgr4_range_census by shader and layout, Ryujinx run rcs1):** one layout carries most of the converted
  bytes, vertex shader 61BB1E0DFFAFF94A's 24-byte vertices (over 1 GB in 9 minutes, ~80 % of a window's), whose three
  elements are 16-bit pairs copied with their halves swapped back; the next, DFC0B8B00EDDF172's 36-byte one, already
  converts in one pass. Those are permutations of the guest's bytes, not decodes: the CPU's part is a copy, and a
  shader form would trade it for a raw upload of the same size unless the raw bytes go to the GPU anyway. Whether they
  do in the driven race (the fetch copies of the rewritten buffer) is the census's last column ("raw already queued"),
  to be read on the console: phase 7 waits for it.
- **`pgr4_vertex_halves_one_pass` (A/B 487), from that census:** a stream whose elements all swap their halves back (laid
  out as the guest's) converted through ConvertVertices' chunked path, an element at a time into a stack chunk and then a
  copy out, because one swap mode a stream was all its one-pass case took. All halves swapped is one permutation too
  (the endian mode ^ 3): one pass straight into upload memory, the same bytes. Checked under the store-cards verify
  against the element-by-element conversion.
  Ryujinx run vf7 (every verify on, 10 minutes): the one pass took VS 013CCFACAECEC7B9's 24-byte layout and never
  differed from the element-by-element conversion.
- **`pgr4_present_cpu_acquire` (A/B 488): the render thread's wait at each present.** With the frame's submit made by
  the command stage, PresentLocked waited for the stage to have submitted every kick list of the frame
  (WaitStagedKicksLocked, fix 0006 of A/B 472) before the swap chain's acquire, because dkQueueAcquireImage is a queue
  operation and a deko3d queue is one thread's at a time. The console's stage waits (the record worker's line, the
  present's most of them): 1.7-2.5 s of every 10 s of the render thread in the user's St Petersburg run of 12-06
  (median, 90th percentile), 0.4-1.0 s in Tokyo (b20): the render thread and the stage in step once a frame. The acquire is
  two halves in deko3d: dkSwapchainAcquireImage (the CPU's: the window's next buffer and its release fence, NWindow under
  its own mutex, no queue) and dkQueueWaitFence (the queue's). The render thread now takes the image on the CPU
  (plume `Deko3DAcquireImageOnCpu`), the fence rides on the frame's acquire semaphore, and the thread that submits the
  frame (the stage) puts the queue's wait in right before the frame's lists (executeCommandLists): the same queue order
  as before. The wait for the stage's last present stays (the window gives a buffer only after the last one is queued,
  and dequeue blocks holding the window's mutex). The 10 s `[latency] present waits` line times the three waits.
  Ryujinx run sg1 (the command stage on, any core; every verify on; in-run A/B 488 at 10 s): no fault in 10 minutes,
  St Petersburg's race drawn; the kick-submit wait 0-1 ms a 10 s with it on, ~290 ms off; the wait for the last present
  stayed 19-32 ms. (Ryujinx's timings say nothing of the console's.)

### The console's numbers (2026-12-07 evening, build e2 = 4371109c, driven Tokyo, no PGO or LTO)

Time Attack, Tokyo's Shinjuku Kabukicho Loop, the Mini Cooper S, steered by the minimap (scratchpad nav_tokyo.sh and
bench_tokyo.sh), the in-run A/B at 5 s halves, two runs of 7 minutes:
- **The render thread busy 30.9-31.4 ms a frame, 28.4-28.8 fps** (b20 of 12-05: 39.1 ms, 24.2 fps; the PGO build of
  12-06: 24.7 ms, 29.3 fps). 11.7 us a draw, ~2,650 draws a frame; about 85 % of it emulation (rt_areas.py).
- **A/B, 13 cycles each (us a draw):** 479 -2.5 %, 480 -3.0 %, 482 -2.7 %, 485 -1.4 %, 486 -1.4 %, 484 -0.7 %; 481,
  483 and 487 within the noise; 488 +1.25 fps (both runs). **478 +7.5 % (worse)** with host packets on, and host packets
  themselves (A/B 65, two more runs) neutral: `banjo_renut_host_packets` stays off, so 478 does nothing.
- **The range census:** "raw already queued" 0 MB for every shader: the converted ranges' raw bytes do not reach the
  GPU, and their decode is ~2-3 % of the render thread: phase 7's ceiling.
- **The submit worker and draw runs (run e2_sw):** 32.0 ms a frame, no better (and a busier core 2): stay off.
- **The steady census (pgr4_steady_census, run e3_steady):** ~60 % of the fast path's draws change only their geometry and
  constants (68 % only geometry fields); the others move texture inputs (28 %), render state (15 %), spec answers
  (15-21 %), key inputs and the bound pipeline (17-18 %), shaders (6-10 %).
- **Mesh objects:** ~600k draws a 10 s, 65 % of them proving their copies for a new interval (three intervals a frame):
  ~1,300 reproofs a frame, the bulk of PagesClean's 2.9 % and MeshObjectHit's share of WholeGeometryTry.

The user's goal from here (19:05): the render thread busy at 20 ms a frame in this race without PGO or LTO, by removing
emulation (no inlining or layout work: PGO and LTO do that).

- **`pgr4_key_spec_kept` (A/B 489):** the fast path compared the kept pipeline key with the spec answers (its spec words,
  plain fetches, clip bit and FetchSpecDiffers: 0.7 % of the thread alone) at every draw. Only the spec answers' remake
  can change them (g_spec_gen counts remakes; consecutive fast draws cannot touch the key's cache entry in between), so
  the compares run only after a remake or with another key. Ryujinx kv1 (every verify on): ~230k draws a 10 s skipped
  them, the verify's full compare never differed.

- **Where a draw's time goes (pgr4_steady_census with its section and sub-timers, run e6_subtimers at 1020 MHz;
  the timers add ~0.5-1 us a draw):** a steady fast draw ~6.4 us, the others ~20 us. The others' extra: FillTextures
  3.2-4.0 us, the fetch data 1.9-2.7 (DescribeBoundFetches and UploadVertexFetchData), the spec answers made again 1.7,
  streams 1.3 (0.45 steady), float constants 1.24 (0.75), shared constants 0.84 (0.3), texture prefetch, render state,
  key and pipeline ~0.6 each, bools and viewport ~0.2 each. The non-steady 40 % of the draws are over half the thread.
- **Per-material fast states, measured first and not built (pgr4_material_census, run e7_material):** a key over every
  device word but the geometry's (kept a delta at a time) changes at 25-35 % of the deltas, and a 2-way pool finds the
  new material again 10-18 % of the time (64 entries 10-16 %, 256 entries 13-18 %): ~630 material changes a frame, met
  again too far apart for a pool of whole fast states (~6.5 KB each with the shared block) to hold.
- **The fetch copies (pgr4_fetch_copy_census, run e7_fetch):** 344-1,466 MB a 10 s. The largest by far: vertex shader
  9C00C7A0A8B29A79's two fetch constants into the rewritten buffer, each from the draw's offset to the buffer's end
  (~2.45 MB, the same end): up to 236 copies a 10 s each, already one a kick (pgr4_fetch_copy_contained reuses the later
  draws' ranges inside the first). A GPU mirror would still copy the ~2.5 MB the game rewrites every frame: near the floor.
- **`pgr4_spec_keeps` (A/B 491), off:** the spec answers of the last 8 states kept and swapped back in when their inputs
  hold. On the console (run e8_ab491, 33 cycles) +3.4 % a draw: a quarter of the remakes found, and every miss copied the
  1 KB keep into the ring. Left in, off.
- **489 on the console (run e8_ab491, 31 cycles):** -0.6 % a draw, within the noise: the compares it leaves out were
  cheaper than the profile's share suggested. Left on (exact, verified).
- **The console's clock:** run e4_steady ran at CPU 2397 MHz (the console charging with a clock profile): 15 ms a frame,
  not comparable; every run's rex_profile.log "clocks:" line is checked since. From 20:20 the user's performance overlay
  is on screen in the runs: the render thread measured ~34-36 ms a frame in them (31 before).

- **`pgr4_texture_slots_kept` (A/B 492):** at a fast draw's texture fill, the slots whose device bytes (fetch constant and
  texture word), header and texture generations are the last fill's keep their words; only the others go through
  FillTextures. Ryujinx tk1: ~420k slots kept a 10 s (4.3 a fill), verify clean. Console e9_ab492 (63 cycles): +0.9 % a
  draw, within the noise: a slot answered by its last answer was already cheap.
- **Where FillTextures' time is (the census's cases, run e10_cases):** fills with a bind ~25k a 10 s at 13-22 us; fills
  whose slots went through the memo ~75k at ~2.6 us; the rest (~85k at ~4.5 us) are mostly the memo's frame check
  (RefreshBindingLocked: 150-200k a 10 s, ~500 a frame, each texture's content proven by its cards once a frame). The
  spec answers made ~100k at ~3 us (kept by their words 1 us, kept 0.15 us); fetch data uploaded 20-95k at 3.4-12 us.
- **The vertex conversion on the command stage (the user's one-off exception, 22:05): measured and not taken.** The
  fills converted at the kick (FlushVertexFillsLocked) are ~2 % of the render thread (ExpandElement 1.0 %, SwapWords 0.5 %,
  CopyElementWords 0.3 %, the rest 0.2 %) plus the fetch copies' memcpy. Moved to core 3 they would have to be done before
  the frame is marked done (QueueFrame's ++g_frames_done releases the game thread, which then writes the next frame's
  vertices) and before any fence completion: the render thread would wait for the stage there, the wait 488 removed
  (0.4-1.0 s a 10 s in Tokyo): more than the conversions save.
- **`pgr4_page_serial_groups` (A/B 493):** each 16 pages' newest serial kept with the page serials (one writer, serials
  only grow), so PagesClean reads a clean range's serials only where its group is not older than the proof: the textures'
  frame checks and the mesh reproofs read 64 bytes of serials a 16 pages, mostly cold. Console e11_ab493 (32 cycles,
  in-run A/B with 492): 493 +0.4 % a draw, 492 -0.3 %: both within the noise (spread ~0.9 %). Kept on: exact, verified.
- **Where the texture slots go (e11, a 10 s):** the slot's last 165-450k, the memo 200k, the memo with the frame's check
  only 175k (~580 a frame: each texture's content proven once a frame), bound 34k (~115 a frame). The memo's misses
  before a bind: "another entry" 30k, an earlier frame 2.5k, an earlier texture epoch 1.6k. So nearly every bind is a
  texture whose memo entry another took (or never had one): `pgr4_texture_memo_8k` (A/B 494) doubles the memo.
- **`pgr4_spec_keeps` again, by pointer (A/B 491):** nine keeps, the current one a pointer into them; a miss makes the
  answers in the next keep (round robin, never the current) and nothing is copied. Ryujinx sp1 (every verify on):
  clean. Console e12b_clean (31 cycles, no census): **+5.0 % a draw** (spread 1.35): ~120k searches a 10 s found ~20k,
  and a search reads each keep's far lines and asks SpecInputsSame of every keep with the draw's shaders. Off again.
- **`pgr4_texture_memo_8k` (A/B 494):** e12b_clean -0.8 % a draw (spread 1.02), within the noise; "another entry"
  misses ~30k a 10 s before, 15-27k with it on half the time: most binds are not the memo's conflicts. On (exact).
- **The material census by field (pgr4_material_classes; e12, the console's race):** ~564 material changes a frame;
  18 % were met earlier in the same frame, **1.4 % in the frame before**. Without the bools field (bool and integer
  constants, the clip planes) 25.6 % came back from the frame before; without the targets 13.7 %; without the texture
  fields 60 % were met within the frame; the shaders and declaration alone ~100 % within two frames. So a material is
  new frame to frame because of the clip planes or targets, and within a frame mostly because of its textures. Census
  v2 (run e15) splits the bools field and counts up to 3 frames back; the bind census (pgr4_bind_census) asks whether
  the binds' textures come back by header, fetch words or data; the spec census (pgr4_spec_census) why the spec
  answers are made again (shaders, targets, the slot dims epoch, words).
- **Run e15 is void:** the censuses slowed the menus (~21 fps) and nav_tokyo.sh's fixed waits picked another car and
  never started the race; every line was the Time Attack menu. Census builds now use nav_tokyo_slow.sh (waits x1.8),
  and a run counts once its texture slots jump to race levels (~15k to 100k+ a 10 s "slot's last").
- **The censuses in the race (run e16, ~22 fps with them on):**
  - Materials: ~629 changes a frame (~22 % of the draws). Met again within four frames: every field 34 %; without the
    clip planes 67 %; **without the clip planes and the targets 98.4 %** (74.7 % from the frame before). PGR4 writes
    clip plane words it never enables (no user clip plane draw logged), and its target words differ from one frame to
    the next. A per-material pool keyed without those two would find nearly every material again.
  - Spec answers: made again ~90k a 10 s: other shaders ~28k, **other words read ~60k, 95 % of them the bound fetch
    words alone** (one shader pair, meshes of other strides, offsets or slots); the slot dims epoch under 350.
  - Binds: ~14k a 10 s with the 8k memo (e11, 4k: ~34k): 494 halved them, which its in-run A/B could not show (each
    switch of the set mapping emptied the memo for both halves). ~11k still found no entry, 86-93 % of them a
    texture and fetch bound this frame or the one before: crowded sets.
- **`pgr4_spec_bound_only` (A/B 495):** when only the bound fetch words differ from the kept answers' (every other
  word they read the same, the texel step words included), only FetchSpecWords is made again; SasrtSpecWordsOf, the
  plain fetches and the clip bit read none of those words and are kept. g_spec_gen moves, so the key compares again.
- **`pgr4_texture_memo_4way` (A/B 496):** the memo's 8,192 entries as 2,048 sets of four by a 64-bit mix, the oldest
  frame's way the victim; the fast path prefetches the set's four compared lines instead of looking the entry up.
- **Ryujinx sb1 (495 and 496 in-run, every verify on):** 0 differences in ~220-270k draws checked a 10 s; the spec
  answers' verify never differed (495 made the fetch answers alone 15-22k times a 10 s).
- **Console e17_ab495 (64 cycles, 496 on throughout):** 495 +0.1 % a draw (spread 1.57): the remake it saves is cheaper
  than the census's timers made it look. Left on (exact, verified). Binds with 496: 6-8k a 10 s (e16's two ways
  ~14k, e11's 4,096 entries ~34k), "another entry" 2-3k.
- **A per-material pool's ceiling (run e18: the steady census split by the state key, the race):** the draws that are
  not steady (~30 % of them) are nearly all material changes: ~120k a 10 s changed and met within four frames at ~21 us
  each, ~3k changed and new (binds and uploads, 60-110 us), ~13k not steady with the material kept (~22 us). Of a met
  change's ~21 us, the parts a material's own state keeps are the texture prefetch (0.6), FillTextures (4.8, most of it
  the frame's content check when the state is from the frame before), after the fill (0.3), bools and viewport (0.5),
  render state (0.9), spec (1.8), key and pipeline (0.7) and the shaders' lookups: ~4-8 us a switch.
- **`pgr4_material_states` (A/B 497):** a fast state by material (1,024, two ways by the state key: the material words
  but the clip planes and target words, kept a delta at a time in DeviceForDraw). A draw of another material than the
  draw before switches to its material's state: the persistent shared block's lines that differ from the state's own
  copy are put back and marked for the push (and left out of the spec answers' lines: they are the words its answers
  last saw), its bookkeeping (DrawSharedTrack, the clip plane flag, the spec lines seen) restored, the per-slot last
  answers forgotten, its own spec keep current, and the fields its key does not cover (the geometry's, the target
  words) taken as changed; the draw's sequence continues from the state's last draw. Everything else the fast path
  tests compares the state's own record with the device, the global epochs and guest memory as after a draw of the
  same material: a state from an earlier frame refills its textures (the frame check), one whose pipeline cache entry
  another key took (FastPipeline::fill) makes its key again, and the depth restore's write sequence is the draw
  before's. A material without a state takes a copy of the current one (as without states); a draw without a key
  (a whole capture) leaves the current state keyless, as does the full path's store for a state of another material.
  - Ryujinx ms1/ms2 (every verify on, banjo_renut_persistent_shared_verify too): the fast draw verify clean (0 in
    ~270-290k draws a 10 s), ~76 % of the switches to a state of their own; but the persistent block's verify found
    texture slot words left after a put-back block (182 words in a run, all at draws that put a state back, none with
    the states off): a draw that missed the fast path after the switch went the full way, whose chain reuse took the
    texture words of the draw before, no longer the block's. Fixed: a put-back block marks every field and chunk
    changed in the chain's hint (the fast path reads its own fields).
  - **Console e19_ab497 (63 cycles): +16.7 % a draw** (16.76 against 14.36 us; spread 1.67): ~85k switches a 10 s, so
    ~20 us more a switch. The profile is the usual one, a little slower everywhere (MaterialStateForDrawLocked 1.1 %):
    the cost is the states' memory, 1,024 of ~7.7 KB (8 MB) against the A57's 2 MB L2. A switch writes the block out
    (25 lines), compares the state's block (25 lines) and then the fast path reads a cold FastState (~80 lines): ~130
    misses at ~150 ns. The one state of before stays in the cache because every draw uses it. A state small enough to
    stay cached would hold too little to save its misses.
  - The chain-hint fix did not clear the verify's finds (Ryujinx ms3: still texture slot words after a put-back, never
    with the states off). With the feature slower anyway, **its code was taken out again** (the key, the states, the
    switch); kept: the persistent block's verify census by kind, and the exempt-lines mechanism, which 498 uses.
- **`pgr4_spec_lines_narrow` (A/B 498):** two exact narrowings of the spec answers' word compare (the e18 case census:
  ~130k "kept by their words" a 10 s at ~1.4 us). The compare reads only the groups of words whose lines were written
  since the answers last held (texture and sampler words, the fetch slots 64-95, the scalars, the bound fetch
  entries; the texel step words with the texture words): a group whose lines were not written holds what the answers
  saw. And a fetch upload that moved only its copies' offsets (not a slot's byte order, bits 0-1) and the fetch byte
  count (not screen_space, which shares its line) leaves those lines out of the answers' lines at the push.
  Ryujinx sl1 clean (its scene uploads no bound fetch data: the second part never ran there); console e22 (61 cycles):
  **-0.5 % a draw** (spread 0.87), the uploads left out 30-57k a 10 s.
- **`pgr4_literal_groups_kept` (A/B 499):** a shader's literal registers' groups (RegisterGroups of its literal mask)
  made once with its literal runs instead of at every push of its float constants (~7.6 % of
  PushFloatConstantsGroups' samples in e17).
- **`pgr4_fetch_none_kept` (A/B 500):** the fast path's fetch data section skipped for a vertex shader that fetches
  nothing by address after a draw that left no fetch words in the block (no bound entry, fetch slot or fetch data):
  nothing to describe, upload, put back or mark ("fetch data none", ~450k draws a 10 s in e18).
- **Ryujinx fn1 (499 and 500 in-run, every verify on): clean. Console e23 (31 cycles each): 499 -2.6 % a draw
  (spread 0.78), 500 -2.4 % (spread 1.39)**; the run 13.84 us a draw, 34.9 ms a frame, 27.1 fps (e22: 14.36, 37.1).
- **A/B 501:** the fast path's texture prefetch asked for each sampled slot's memo set (four lines with 496) even for
  slots whose last answer FillTextures then takes without the memo; now only for the others (~1.7 % of FastDrawLocked's
  samples in e17). **A/B 502:** the sample mask recorded on the proxy only when it changes on the list (Bound,
  reset at each list); the stage's plume left the same mask out per list, so the render thread recorded and the stage
  decoded a word at every draw for nothing. Also the steady census's switch read once a draw (43 calls) and its
  arrays zeroed only with it on. Run e24 is void (the nav reached the main menu's marketplace dialog, no race); e25
  (nav_tokyo_slow.sh): **501 -1.6 % a draw (36 cycles, spread 0.97), 502 -0.7 % (37, spread 0.80)**; the run 13.13 us a
  draw, 34.6 ms a frame, 27.1 fps.
- **A/B 503:** TexelStepKnown at scale code 0 (most textures) is the slot's size test alone; kept per slot as a byte
  beside its sizes (set where they are) instead of a call into the video state for them at every texture word the
  spec answers make or compare (SsasrTexelStepWords 0.6-0.8 % of the thread). Ryujinx ts1 clean; console e26
  **-0.5 % a draw** (73 cycles, spread 0.98); the run 12.88 us a draw, 32.4 ms a frame, 27.7 fps.
- **A/B 504:** the memexport buffer's binding (storage slot 14, which nothing else binds) recorded only when it changes
  on the list, as 502 for the sample mask: the stage's plume compared slot 14's extents and left it out, after the
  render thread recorded it and the stage decoded and prefetched it at every draw (~6.5 proxy commands a draw, 4.3-4.8M
  a 10 s). Ryujinx me1 clean; console e27 **-0.9 % a draw** (73 cycles, spread 1.31). With it, DeviceForDraw reads its
  diagnostics' switches once a call (one was read per chunk).
- **The steady census again (run e28_steady, all of the above on):** steady draws 6.6 us, the others 20.3 us. The
  largest cases a 10 s: fills answered by the frame's content check 93k at 4.8 us, fetch data uploaded 70k at 4.4,
  fills with a bind 6.3k at 47 (now rare, nearly all new textures and their uploads), memo fills 82k at 3.3, spec
  made 51k at 3.1, kept by their words 133k at 0.8 (1.4 before 498).
- **`pgr4_fetch_pool_skip_contained` (A/B 505):** a draw with a fetch copy inside one queued this kick does not try the
  fetch cache: the rewritten buffer's draws each started at another offset, so each was a new cache entry that emptied
  the one before and read the cards of its ~2.4 MB to find it written. Ryujinx fc1 clean; console e29 **-0.6 % a draw**
  (73 cycles, spread 1.24), ~26-77k draws a 10 s.
- **A/B 506:** FillTextures' first pass looked each slot's memo entry up (four cold entries with 496) only to prefetch
  its transition target (~22 % of FillTextures' samples in e28); with four ways it now asks for the set's lines and
  the second pass looks the entry up. Ryujinx ft1 clean (304,228 draws verified, 0 differ); console e30 **-1.7 % a
  draw** (71 cycles, spread 1.32), 12.75 against 12.97 us.
- **`pgr4_mesh_next_prefetch` (A/B 507):** a frame's draws come in the last frame's order, but each mesh object's
  entry (2 MB of them) was asked for only as its probe hashed the key, and touched straight after (the first compare
  ~12 % of WholeGeometryTry's e28 samples); its reproof's copies and cards only as they were proven. Each entry now
  keeps the entries the next two mesh draws took after it (12 free bytes of its third line): a hit asks for the lines
  of the entry two draws on and, from the next one's (asked for a draw ago), the copies and card lines its reproof
  will read. Prefetches only. Ryujinx nx1 clean (306-309k draws verified a window, 0 differ; ~260k entries a 10 s
  asked for ahead). Console e31 (with 508, 35 cycles each): **+1.0 % a draw** (+0.13 us, spread 1.15 us: under one
  standard error): no gain shown. The chain's read of the next entry for its reproof is a miss of its own when that
  entry's lines have not come yet, and the links dirty the entries' lines: what it hides it pays back.
- **`pgr4_texture_epoch_prefetch` (A/B 508):** the two epoch buckets a slot's answer compares (16 KB tables 8 KB apart)
  were read cold at the compare (~12 % of FillTextures' e28 samples); the first pass asks for both with the memo set.
  Console e31 (37 cycles): **+3.7 % a draw** (+0.45 us, spread 1.19 us: ~2.3 standard errors), worse.
- **`pgr4_rr_covered_skip` (A/B 509):** a fast draw's write of a colour target with a tracked resolve
  (ssasr_resolve_dirty_rect) read the four entries' destinations (five lines of the target) and noted its rect into
  each, though the main resolve's union is the whole target a few draws into the frame (~2 % of the render thread in
  e28 with the caller's test). The draws are counted on the target's hot line (each entry's count is the target's less
  its base: the resolve's test of every write being known reads the same number), and only the entries whose union is
  not whole yet are read (a mask beside the count, every entry opened again where the target's size is set). Exact:
  every rect is cut to the target, so a whole union is what any later draw leaves. Checked under the fast-draw verify
  (the mask against the destinations, a closed entry's union against the whole target): Ryujinx rc1 and e33v, no
  find, 258-275k draws verified a window, 0 differ, partial resolve copies still taken. Console e33 **-3.0 % a draw**
  (74 cycles, -0.39 us, spread 1.14 us: ~3 standard errors), 12.64 against 13.03 us.
- **The steady census with FillTextures' parts (run e35_steady, 509 on, 507/508 off), a 10 s of the race:** steady
  draws 6.9 us, the others 20.3 us (textures 6.0 of it). The fills' slots by path: the memo's answers 182k at 0.59 us,
  answered at once by the content check (GPU-written, checked this frame) 31k at 0.97, linear textures 290 at 14,
  **tiled textures proven by their store cards 148k at 2.79 us** (~4 % of the render thread: the frame's content check
  of each texture at its first use), hashed 1.6k at 7.6. Fills with a bind (a new texture's lookups and descriptors)
  6.7k at 38.8 us a call (2.1 slots), ~2.6 %. The "fills of last answers only" of before were these content checks
  (counted neither as memo answers nor as binds).
- **Two exact trims with it (no A/B of their own, under the noise):** 498's copy of the 32 fetch slots is taken where
  the fetch section starts, not at every draw (the section is skipped at ~60 % of the race's draws, A/B 500, and writes
  nothing then); the EDRAM stencil note takes the four key fields it reads from the fast path's hot copy (KeyHot)
  instead of the key's third and fourth lines at every fast draw (EdramStencilNoteDrawLocked ~0.8 % in e28).
- **`pgr4_lock_scan_since` (A/B 512):** a texture's content check after any CPU lock scanned all 64 slots of the lock
  ring (four atomics each); it now visits only the slots of the serials since the texture's last check (serial s is in
  slot s & 63; a slot holding another serial, or 0 while written, is one the whole scan skips too). Exact.
- **`pgr4_texture_check_ahead` (A/B 513):** the content checks come once a frame per texture, in nearly the last
  frame's order, a few draws apart, and their cost is cold lines (the texture's record, its extent's cards in four
  views and their serial groups). Each check is kept in this frame's list (the record and its extent's pages), and
  asks for the lines of the check that came after it in the last frame's list, found by its place there (kept in the
  record, so an order that shifts finds its place again at the next check). Unlike 507, nothing is read to find what
  to ask for: the lists are dense and read in order. Prefetches only. Ryujinx e37v clean (267-270k draws verified a
  window, 0 differ). The console run e37 measured nothing: the A/B list took targets up to 511 only and left 512/513
  out (it says so in the log); the range now goes to 1023. In e37 ~152k checks a 10 s were asked for ahead and 99.6 %
  of them were the next check: the order holds. Console e38 (75 cycles): **+0.6 % a draw** (+0.08 us, spread 1.32:
  half a standard error): no gain; off by default. With 507 and 508 the third look-ahead prefetch that does not pay
  on the A57: a prefetch a draw or more ahead hides a miss the draw would have overlapped anyway, and costs its own
  issue slots and fill buffers; what pays is not reading the lines at all.
- **`pgr4_clip_plane_kept` (A/B 514):** the user clip plane read the control packet's line at every fast draw (a miss
  at most: SetUserClipPlane ~0.8 % of the render thread in e37). The fast path keeps the plane while the control
  packet and the clip planes (kFieldViewPackets, kFieldBools) did not change since the chain draw before it set them;
  the full path's calls and the block's set-up end it. Exact; checked under the fast-draw verify.
- **`pgr4_fetch_contained_first` (A/B 515):** 505's test already finds each fetch copy inside one queued this kick; the
  copies were then looked up in the fetch copies' table first, whose entry for PGR4's rewritten-buffer ranges is an
  earlier flush's copy proven by the cards of the whole range (a draw's offset to the buffer's end, ~2.4 MB) and found
  written, before the contained offset was taken again. Now the contained offsets found once are used first. Exact:
  both hold the range's guest bytes as the kick reads them.
- **`pgr4_fill_first_pass_skip` (A/B 516):** with 506, FillTextures' first pass only asks for lines, and the fast
  path's own texture section asked for the same ones (headers, memo sets, the slots' last answers tested) just before
  calling it: the census's "first pass" ~0.55 us a fill. Left out for that call. Prefetches only. Console e40 (74
  cycles): **-0.7 % a draw** (-0.08 us, spread 1.04: under one standard error), kept: it removes repeated work.
- **514 and 515 on the console (run e40, both on in both halves):** 452k clip planes kept a 10 s; 58-78k fetch copies
  a 10 s read inside a queued copy before the copies' table (515 never fires in Ryujinx, whose race car stands still).
  Ryujinx e39v (514) and e40v (514-516): 259-297k draws verified a window, 0 differ, the kept planes the device's, no
  card verify find. Console e42, 515 alone (73 cycles): **-0.8 % a draw** (-0.10 us, spread 1.11: under one standard
  error), kept. (The contained offsets now answer 44-85k copies a 10 s, ~7k before: the table's cheap "queued since
  the last flush" answer came first for most, so the ~2.4 MB card proofs were rarer than thought.)
- **The census with the card proofs timed (run e41_steady, a 10 s of the race):** 858k card proofs (PagesClean) of
  21 pages on average at 0.37 us, 319 ms in all; 340k mesh reproofs (a mesh object's parts proven again for a new
  kick interval, 62 % of the mesh draws) at 1.11 us, 377 ms; 174k texture content checks proven by the cards at
  2.83 us a slot, of which the card proof is ~0.7 us: the rest is the check's own path on the cold texture record
  (its fields over four lines) and the slot's.
- **`pgr4_chunk_words_neon` (A/B 517):** a changed 64-byte chunk's 16 words compared as four vectors, the equal lanes
  narrowed and weighted into the mask (485's ChunkChangedFields loop, ~1.8 % of the render thread in e37: sixteen
  loads, compares and shifts a chunk). The same mask; under the deltas verify both are made and compared (Ryujinx
  e42v: 271-274k draws verified a window, 0 differ, no mask differs). Console e43 (71 cycles): **-1.3 % a draw**
  (-0.16 us, spread 0.93: ~1.5 standard errors), 12.14 against 12.30 us.
- **The texture record's check line:** the fields a tiled texture's content check reads and writes moved together on
  one 64-byte line, the lock serial and the layout (which every memo answer's transitions read) on the next: they were
  spread over four. A layout change, no switch. Ryujinx e43v: 289-291k draws verified a window, 0 differ.
- **The ring's backlog (a statistic, the 10 s [latency] line):** the items queued ahead of the render thread as it
  starts a run, to tell how long a draw's capture waits between the game thread writing it and the render thread
  reading it (the ring holds 16,384 items: a capture written thousands of draws ahead is out of the L2 by then).
  Console e44: 330-2,470 items on average a 10 s, 3,400-5,800 at most: the game thread is ~0.6 frame ahead.
- **514 alone (console e44, 74 cycles): -0.9 % a draw** (-0.11 us, spread 1.16: under one standard error), kept.
- **`pgr4_ring_backlog_cap` (A/B 518):** from the backlog: the game thread waits at a draw's entry, before any lock of
  queued.cpp's, while more than 512 items are queued (every 32nd draw looks; yields, running the ready callbacks,
  until the backlog is under half, 2 ms at most), so a draw's capture and ring slot are still in the shared L2 when
  the render thread reads them. The same items in the same order; no lock is held across the wait and it never
  blocks the render thread. Ryujinx e45v: no stall, 289-299k draws verified a window, 0 differ (backlog 364 on
  against 2,127 off). Console e45 (74 cycles): **-3.2 % a draw** on the render thread (-0.40 us, spread 1.36: ~2.5
  standard errors), render ms a frame 28.6 against 29.5, but **-0.9 fps** (27.7 against 28.6, ~3 standard errors):
  the game threads waited ~1 s a 10 s, and the game thread is on the frame's critical path too (frames ~35 ms with the
  render thread ~30 ms busy and the GPU ~24). Off by default; what it shows is that the captures' reads are cold.
- **`pgr4_ring_prefetch_whole_delta` (A/B 519):** the render thread asked for the next draw's capture object (three
  lines) and its delta's first six lines; a delta's chunks and constant groups run past them. The pusher now gives
  the delta's length with the item (two spare bytes of the ring slot, cleared as the slot is emptied), and the rest of
  the delta (to 24 lines) is asked for too, a draw ahead. Prefetches only. (Deltas average ~295 bytes, 2.2 chunks and
  1.9 constant groups: the six lines asked for before covered most.) Ryujinx e46v: 238-250k draws verified a window,
  0 differ. Console e46 (74 cycles): **+0.2 % a draw**, no gain: off by default. So 518's gain was not the captures'
  own lines: more likely the game thread's cache traffic left out while it waited (the cores share the L2).
- **`pgr4_capture_give_readonly` (A/B 520):** the render thread's give-back of a capture wrote two of its fields (the
  binding reset, the measured flag) after the game thread had written the capture on its core: each store took the
  line back across cores, for fields read again only after the capture is taken again. The game thread now clears
  them as it takes the capture (Fresh, every Take path), and the give-back only reads it. The same values. A first run
  (e47) left RunCaptureItem's own clear of the binding after it is applied, a store into the same line at nearly
  every draw: +0.2 %, no change; e48 leaves that one to Fresh too. Ryujinx e47v and e48v: 0 differ. Console e48 (73
  cycles): **+1.0 % a draw** (+0.13 us, spread 1.00: about one standard error), no gain: off by default.
- **`pgr4_upload_clean_evict` (A/B 521):** the ring cleaner's publish of upload ranges cleaned the lines and kept them
  (dc cvac, "for the ring's next pass"); PGR4's race writes ~3.3 MB of uploads a frame, more than the shared 2 MB L2,
  so a kept line is evicted before the next pass and meanwhile holds room. Now cleaned and dropped (dc civac). The
  same bytes for the GPU. Ryujinx e49v: 260-274k draws verified a window, 0 differ. Console e49 (73 cycles): **+0.7 %
  a draw, -0.4 fps** (about two standard errors on the fps): off by default.
- **Defaults after this round (e50):** every pgr4 switch on but the seven that measured no gain or worse (491's
  pool, 507, 508, 513, 519, 520, 521) and 518's cap (0: it cost fps).
- **The stage's commands by kind (pgr4_proxy_op_census, run e28, the race, ~760k draws a 10 s):** float constant pushes
  1.24-1.35M (1.7 a draw), DrawIndexed 757-819k, SetVertexBuffers 740-791k (each mesh's copies are another binding),
  shared constant pushes 623-661k and their line notes 280-306k, SetPipeline 157-167k, SetIndexBuffer 84-97k (the
  pool chunk's binding kept, A/B 38), fetch data binds 73-88k: ~5.7 commands a draw, nearly all of them the draw's
  own data now.
- **Run to run (the overlay on, driven Tokyo, run_stats.py from the drive's start):** e9 14.65 us a draw (37.2 ms a
  frame), e11 14.01 (36.1), e12b 13.88 (38.4), e17 14.26 (35.9), e22 14.36 (37.1), e23 13.84 (34.9), e25 13.13 (34.6),
  e26 12.88 (32.4), e27 13.23 (33.8), e28 13.29 (35.2); before the overlay e2 12.5 (32.6). (Not the overlay: the
  console's memory clock was 2,733 MHz up to e5 and 1,600 MHz from e6 on, a system setting; e2 again at 1,600 MHz,
  12-08: 13.7 us a draw.)
- **Where it stands (2026-12-08 ~03:30):** the in-run A/B steps kept since the evening add up to ~10 % (498 -0.5,
  499 -2.6, 500 -2.4, 501 -1.6, 502 -0.7, 503 -0.5, 504 -0.9; 494/496 the binds from ~34k to ~6-8k a 10 s), the runs
  from ~14.3 to ~13.0 us a draw with the overlay on. 16.5 ms a frame is ~6.3 us a draw at ~2,600 draws: still about
  twice away. What is left is mostly memory latency (the lookups' and proofs' cache misses, the hand-over's cross-core
  lines), not work that is done twice; the exact skips left are 0.5-2.5 % each.
- **e2 against e50, back to back (2026-12-08 morning, the same toml with no A/B, the overlay off, memory at 1,600 MHz,
  driven Tokyo, run_stats.py from the drive's start; runs cmp_e2_a, cmp_e50_a, cmp_e2_b, cmp_e50_b):** e2 13.72 and
  13.69 us a draw, 26.2 and 26.6 fps, render thread 36.1 and 35.5 ms a frame; e50 13.20 and 13.18 us a draw, 27.3 and
  27.9 fps, 34.4 and 32.7 ms. **-3.8 % a draw, +1.2 fps** (the second e50 run drew ~4 % fewer draws a frame). The
  profiles (cmp_funcs.py): FillTextures 5.2-5.6 -> 3.7-4.3 %, DeviceForDraw 5.5-6.2 -> 4.2-5.1 %, the float
  constants' groups 5.4-5.5 -> 4.2-5.0 %, RrNoteDrawWrite and SpecInputsSame gone; WholeGeometryTry the same in the
  second pair (7.2 %; the first pair's difference was the scene).
- **The PGO+LTO build of 12-06 (a769b263) the same way (run cmp_pgo_a):** 9.20 us a draw, 29.5 fps, render thread 24.4
  ms a frame, GPU 25.4 ms, 1 % low 19.5 fps. Its frames (~34 ms) are longer than its render thread or its GPU: the game
  threads and PGR4's own 30 fps make the frame there. Without PGO or LTO, e50's render thread (32.7-34.4 ms) is still
  most of its ~36 ms frame.
- **The fetch data uploads timed (run e51_steady, e50 with the census's parts in UploadVertexFetchData):** 50-140k
  uploads a 10 s at 4.3-6.0 us each (9.2 in e41, before 505/515); a call: the copies gathered 0.66 us, the contained
  lookups 0.43, **the fetch cache's try 1.0-2.4**, the copies' table 0.25, the allocation 0.2, the copies placed 0.2, the
  rest (DescribeBoundFetches, marks, the bind) ~1.3. The copies (~1.9 a call): ~50 % read inside a queued one first,
  ~20 % held from an earlier flush, ~25 % queued (~10 KB each, 340-550 MB a 10 s), 3-10 % from the fetch cache. The
  fetch cache's entries were the rewritten buffer's ranges (each ~2.4 MB, one per draw offset: 220-300 MB held, 50-190
  MB copied and hashed into it a 10 s, a ~600-page card proof per entry and flush) for 6-12k draws a 10 s. "Fetch data
  kept" 165k draws a 10 s at ~1.0 us (the section described the same entries again to find them the same).
- **`pgr4_fetch_cache_small_only` (A/B 522), off:** ranges over 512 KB left out of the fetch cache (read inside the
  kick's queued copy instead). Ryujinx e52v: 0 differ. Console e53 (36 cycles; a first run, e52, was void: a stray
  second drive steered the car too): **+5.6 % a draw, -0.4 fps** (about four standard errors). The big copies pay:
  draws bound to them spare their kick the ~2.4 MB copy of the range. What costs is one entry per draw offset.
- **`pgr4_fetch_same_kept` (A/B 523):** the fast path's fetch data section skipped for a draw whose fetch inputs
  (shader entries, declaration record, shader strides, the fetch, vertex fetch, stream and declaration fields) are
  the draw before's, which kept its fetch data (the same conditions as the section's own keep, before describing the
  bound entries again). Under the fast-draw verify the section runs and its words are compared with the kept ones:
  Ryujinx e53v 2.6-36.8k sections a 10 s, 0 differ. Console e53 (38 cycles): -0.6 % a draw, under one standard
  error; kept (exact, it removes work).
- **`pgr4_es_last_entry` (A/B 524):** renut_edram_stencil's note of a colour target drawn into again after another
  EDRAM write (PGR4 interleaves stencil-writing draws) updates the target's map entry through a kept pointer instead
  of a hash lookup (EdramStencilNoteDrawLocked ~0.7 % of the thread in cmp_e50_b). The map is never erased; the same
  element gets the same values.
  Console e54 (36 cycles): +2.8 % a draw (under two standard errors) and only ~2k notes a 10 s took the kept entry:
  the lookup was not the function's cost. Off by default.
- **`pgr4_fetch_pool_family` (A/B 525), from 522:** each family of big ranges (the same end, the same 16-byte phase
  of the start) remembers its widest fetch cache entry, and a big range inside it reads that copy at its offset: no
  entry, ~2.4 MB copy and hash or ~600-page card proof of its own. The family's entry is proven by the cache's own
  rule once a kick interval. Checked by banjo_renut_fetch_cache_verify (each bound copy against guest memory).
  Console e54 (38 cycles): **-4.3 % a draw** (-0.53 us, spread 1.14: ~2.9 standard errors), **+0.6 fps**; 2-12k
  draws a 10 s read in a family's copy, the fetch cache held 14-155 MB (220-300 before). Kept. Ryujinx e54v (with
  banjo_renut_fetch_cache_verify): ~4k family reads a 10 s where it fired, 0 differ.
- **`pgr4_kick_copies_off_thread` (A/B 526), a step of the hand-over redesign:** the kick's vertex fetch copies
  (FlushVertexFillsLocked's memcpy of PGR4's rewritten buffer, ~2 MB a frame, ~2.8 % of the render thread in
  cmp_e50_b) are made by a helper thread on the command stage's core (~55 % idle in the race), one priority step
  below the stage, while the render thread goes on with the next draws. The job copies the readable bytes (zeros
  past them, as before) and cleans the lines for the GPU after writing them (the ring cleaner may have cleaned them
  first). The kick's submit waits for the job's ticket (StageKickCall, StageSubmitCall, PublishAll and the render
  thread's own submits). Guest memory is read a little after the kick: the bytes the kick's draws read can change only
  once the game knows those draws are done, and every job is made first (a waiting thread makes the queued ones
  itself) before the render thread writes a fence word, reaches a callback marker, counts a frame done, or a drain
  returns. Exact. Ryujinx e55v (every verify on): up to 98 jobs (212 MB) a 10 s made off the render thread, none taken
  over by a waiter, 275 verify lines 0 differ, the race drawn as before.
  Console e55 (74 cycles; ~110-130 jobs, 140-210 MB a 10 s, none taken over): **+0.7 % a draw, -1.1 fps** (about
  five standard errors on the fps): the render thread was no faster without its copies (the helper's ~2 MB a frame
  went through the same shared L2 and memory while it worked) and the kicks' submits waited for the helper. Off by
  default. Lesson: on these cores, memory-bound work moved to another core costs the same in the shared L2.
- **The census of run e56_steady (525 and 523 on):** the kicks queue no big fetch copy any more (the families' copies
  answer the rewritten buffer's ranges); the kick's memcpy (~2.6 % of the thread in e54) is ~57k small copies a 10 s
  (~9 KB, ~500 MB: dynamic buffers the game rewrites every frame). A fetch data upload 3.7 us (6.0 in e51; the fetch
  cache's try 0.13-0.18 us), a kept one 0.17 us (1.0 before 523).
- **Today's defaults, a clean run (cmp_e56_a, the compare toml, no A/B):** **12.08 us a draw, 28.35 fps, render thread
  31.3 ms**, 2,587 draws a frame (e50 this morning 13.2 us, 27.6 fps; e2 13.7 us, 26.4 fps).
- **The cache records' hot line (e57, a layout change):** CachedStream's and CachedIndices' fields a mesh object's hit
  and interval proof read (the copy, its size, the idle passes' frame, the proven interval) first in a 64-byte aligned
  record (they sat 72-144 bytes into the map's node). Clean run cmp_e57_a: 12.24 us a draw, 28.33 fps at 2,645 draws a
  frame: no change beyond run-to-run noise. Kept (exact, no cost).
- **`pgr4_chunk_vertex_streams` (A/B 527), off:** A/B 38's rule for vertex streams: a base-vertex draw's whole copies
  bound at their pool chunk (at the copy's phase of its stride) with the copy's place in vertices added to the base
  vertex, so draws of copies in one chunk keep one binding. Ryujinx e58v: 0 differ. Console e58 (74 cycles): +0.5 % a
  draw, -0.3 fps, within the noise; it took only ~28k draws a 10 s (most base-vertex draws have streams whose copies'
  places differ). Off by default.
- **Moving render-thread work to the GPU (the user, 2026-12-08 ~14:20: "move some work to the gpu if you can"),
  sized by run e59_steady:** the render thread's work is nearly all per-draw decisions (cache lookups, card proofs,
  state tracking), which the GPU cannot take. Its data-parallel part is the kicks' range conversions: 17-50k fills
  a 10 s, ~200 MB guest into ~240 MB host, **82-229 ms a 10 s converting (~1.7 % of the thread)** plus 10-35 ms of
  the stream cache's tracking. The renderer already has a GPU form of ConvertVertices (stream_convert_cs.hlsl, for
  memexported streams), but a GPU form here still needs the CPU to copy the raw guest bytes (~200 MB a 10 s), the
  conversion in a compute list submitted before the kick's list (the kick's draws are recorded before its fills),
  and the shader's decode made exact (it divides; the CPU reads tables). Its saving, the conversion less a raw copy,
  is ~1 % at most: not built. GPU-read guest memory (no copy at all) stays out: the game rewrites its buffers once
  the render thread, not the GPU, passes its fences.
- **527's census (e59_steady):** 220-250k base-vertex whole draws a 10 s looked at, ~92k bound by their chunk, the
  rest with several streams whose copies' places differ: with ~37 % of them, still no gain: the binds are cheap.
- **`pgr4_range_source_memo` (A/B 528) and `pgr4_fetch3d_mask_kept` (A/B 529):** a range draw's stream sources from
  the stream slot's last source (StreamSourceMemo's rule, as the whole draws and the bound fetches already did:
  GetStreamSource read each stream's buffer object header in guest memory at every range draw, ~0.7 % of the thread);
  and the shaders' tfetch3D mask kept from the draw before when the shaders and the depth-only answer are its
  (checked under the fast-draw verify). Ryujinx e60v: 0 differ. Console e60 (36-37 cycles each): -0.3 % and 0.0 %,
  within the noise; kept (exact, they only leave out repeated reads).
- **`pgr4_ring_draw_runs` (A/B 530), the hand-over's items:** the drawing thread's plain draws go to the render ring
  in runs of up to six a slot, run by the render thread as one item (RunRing ~3.5 % of the thread in e54, its hottest
  lines the next slot's line from the game thread's core, the readiness tests and the sequence's store; and a claim
  and a publish each on the game thread). A run's slot is claimed at its first draw (the order is that draw's); its
  draws go into a run buffer beside the ring (one a slot), each counted into the run's state word (position, closed,
  count) by a compare-and-swap. Whoever closes a run publishes it: the drawing thread when it is full or before any
  other push of its own; any other thread before it pushes (nothing it pushes is overtaken by a later draw of the
  run); the render thread as soon as it has caught up with it, also in its sleeping loops (it never waits on an open
  run). A draw whose count lost to a close goes into a new run. The same items in the same order.
  Ryujinx e61v (every verify on): 259-319k draws a 10 s in runs of 5.55-5.75, 0 differ. Console e61 (73 cycles):
  **-4.3 % a draw** (-0.50 us, spread 0.91: ~4.7 standard errors), render thread 28.3 against 28.8 ms a frame, fps
  the same; ~65k runs a 10 s of 5.6 draws, ~92 % closed full, ~8 % before another push of the drawing thread, ~100 by
  the render thread. Kept.
- **`pgr4_ring_draw_runs_12` (A/B 531):** runs of up to twelve draws (a run buffer of four lines), six in the off half.
  Console e62 (74 cycles): -0.8 % a draw (about one standard error), fps the same; runs of ~7.2 on average over both
  halves (~89 % closed full). Kept (exact; it only shares the item's cost among more draws). Ryujinx e62v: runs of
  11.2 in the on half, 5.8 in the off half, 0 differ.
- **What is left in the profile (e61):** FastDrawLocked 27 %, WholeGeometryTry 7.6 %, DeviceForDraw 5.1 % (its hottest
  line the first read of each delta, written on the game thread's core), FillTextures 4.5 %, the float constants'
  groups 4.3 %, PagesCleanImpl 3.2 %, the ring loop 2.5 % and the run loop 1.1 %, the proxy's recording ~3.75 % in
  many small calls. Small out-of-line functions called once a draw (Deko3DRefreshPipeline 0.8 %: ten instructions,
  its samples on its entry and two global loads) cost code and data cache misses: the layout work PGO and LTO do,
  left alone here.
- **e62 again (cmp_e62_b):** 12.27 us a draw, 27.98 fps, render thread 32.80 ms, 2,673 draws a frame: the pair
  12.27 / 12.27 against e56's 12.08 / 12.31. The clean runs do not show 530/531's in-run -5 %: by the profiles
  (cmp_funcs.py cmp_e56_b cmp_e62_b) the ring's loop went from 3.8 % to 0.5 % and the run loop came in at 2.0 % (the
  hand-over -1.3 %), while e62's scene drew ~10 % more draws a frame with more constants work (the float and shared
  constants +2.0 %). A single clean run's scene moves ~2 %; the in-run A/B stays the measure.
- **The goal (the user, 2026-12-08 ~17:40): the render thread at 24.4 ms a frame**, the PGO+LTO build's, without
  PGO or LTO: ~9.2 us a draw at ~2,650 draws a frame against e62's 12.27 (-25 %). rt_areas.py on cmp_e62_a: the host
  renderer's own work 1.56 us a draw, memcpy/malloc/unnamed 0.49, emulation ~10.2 (83 %; e2: 11.6, 85 %), by area:
  geometry 3.03, the hand-over 1.76, textures 1.56, render state 1.52, other 1.19, constants 0.79, targets 0.25,
  hashing 0.12. The emulation has to fall ~30 %.
- **Where the geometry goes (e62's profiles, the census of e60_steady):** a mesh object's hit and its proof at each
  new kick interval: MeshObjectHit 3.3 % of the thread, PagesCleanImpl 3.2 % (its card loads: vld1 at 2541/2494),
  PrefetchCards 1.0 %. 6 kicks a frame; ~65 % of the mesh hits prove their copies again (250-400k a 10 s at ~1.4 us);
  ~1 M card checks a 10 s at ~0.35 us, 730k of them clean against ~80 with a page written. The cards are 1,600 lines a
  view in the race, past the L1 between two checks of a page.
- **`pgr4_card_groups` (A/B 532), a change to the generated code's card marks:** a byte for each 64 cards (one card
  line; rex/system/xmemory.h `rex_card_groups`, 0x4000 bytes), zeroed by every writer after a card it zeroes, behind a
  store barrier (`dmb ishst`): the generated tree's `rex_card_gen_` (renut_pch.h and tools/store_cards.py), the bulk
  copies' runs (banjo_hot_prelude.h `rex_card_mark_`), the hand natives' `CardPage` (banjo_hot_common.h) and the host
  writers' `MarkStoreCardsAt` (which now writes a card only when it is not zero yet, and its groups only when it wrote
  one). All of them write a card only when it is not zero yet, so the barrier and the group's store come only at the
  first store to a page since Renut set its card. A check (PagesCleanImpl) reads its range's groups in the four views
  instead of the cards: a group still 1 holds no card written since the check that set it, which set the group, then
  (`dmb ish`) read the line's 64 cards, set the written ones back to 1 and recorded their pages' serials as the
  cards' check does. Then the serials as before. Exact: a write after the group was set zeroes it (the writer's
  barrier makes its card's zero visible first: with the setter's full barrier, the "R" pattern, forbidden on ARMv8),
  one before is in the line's cards when they are read. A group written again within 256 intervals of its setting (a
  line that also holds pages the game rewrites) leaves that range to the cards' check until then, so such lines do not
  make the game pay a barrier at every interval. PrefetchCards fetches the 16-page serial group instead of four card
  lines. The 10 s line counts the ranges answered by groups, the groups set, the cards found written and the ranges
  left to the cards. Every generated unit is compiled again (the pch). Not for a build with REX_CARD_VIEWS_ONLY off or
  BLUR_CARD_RUN_ALL_PAGES (their marks write no group); on Windows the table would have to be exported from the
  runtime DLL.
  Ryujinx e63v (every verify on, St Petersburg, A/B at 10 s): 0 changed under clean cards (every clean answer hashed),
  no verify differs, the race drawn as before; ~40 % of its ranges were left to the cards there (the emulator's slow
  frames: 256 intervals are seconds of streaming). Console e63 (73 cycles): **-2.4 % a draw** (-0.28 us, spread 0.88:
  ~2.7 standard errors), render thread 27.58 against 28.06 ms a frame, fps the same; ~390-430k checks a 10 s answered
  by groups, 16-50 groups set and 1-3k ranges left to the cards (under 1 %). Kept. The NRO grew 6 MB: the generated
  code's 213,794 card sites each hold the group's store and barrier inline (five instructions in the block a
  card's first write takes), on the game threads: a clean run (cmp_e63_a) against e62's for their time.
  Clean run cmp_e63_a: 12.17 us a draw, **28.81 fps** (the best clean run so far), render thread 30.05 ms at 2,470 draws
  a frame; the main game thread's CPU per draw 1.79e-3 % against e62's 1.88e-3 / 1.94e-3 and e56's 1.92e-3: no cost
  seen on the game threads. Kept as built. With the groups, PagesCleanImpl 3.15 -> 2.50 % and PrefetchCards 0.99 ->
  0.51 %; what is left is mostly the groups' bytes, one line a view (three views' groups of a region 2 KB apart): their
  bytes interleaved by region would make it one line (a change to the generated code's marks again).
- **`pgr4_kept_targets_unhanded` (A/B 533):** a fast draw with the draw before's targets skips their 'handed' tests
  (the ping-pong test, HandOverBeforeDrawLocked's loops: a miss on each target's surface line) while no surface's
  hand-over count moved (g_handed_gen, raised at the two places it changes) since they were seen holding none. Exact.
  Console e64 (36 cycles): +1.4 % a draw, under one standard error; again in e65 (36 cycles): -1.5 %, about one: no
  effect either way. Off by default.
- **`pgr4_mesh_reprove_by_object` (A/B 534):** a mesh object proven again after a kick proves its parts' ranges by
  the cards against its own interval, without reading the copies' records first (a miss each): a current object's
  copies all exist (a drop raises g_mesh_gen) and were proven in or after its interval. The records then take the
  interval and the frame by plain stores. Not under the cards' verify (which hashes every copy CardsProve proves); the
  whole-buffer verify now runs on the fast path's whole draws too. Ryujinx e64v (whole-buffer verify on the fast
  path): 0 differ, ~80k objects a 10 s by their interval. Console e64 (37 cycles): **-2.4 % a draw** (-0.28 us,
  spread 0.59: ~2.9 standard errors). Kept.
- **Clean runs at the same load (scratchpad load_fit.py; 2026-12-08 ~21:40):** us a draw moves with the scene's
  draw mix, not only its draw count. Each clean run's 10 s lines after the drive's start fitted as busy ms a frame
  against draws a frame, the line read at 2,500 draws a frame (its standard error ~0.2 ms; two runs of one build agree
  within ~0.3 ms): e2 34.9 / 34.7, e50 33.5 / 33.2, **e56 30.5 / 30.6**, e57 31.2, e62 31.3 / 31.4, **e63 30.3**, e65 30.7,
  the PGO+LTO build 23.4. So e2 -> e56 -12 %, and e63's card groups -3 %, as their in-run A/Bs said; but e56 -> e62
  **+2.5 %** where 527-531's in-run A/Bs added to ~-5 % (530 -4.3 %), and e65 (534, 535) not below e63 in one run. The
  in-run A/B's us a draw can mislead: 534's on halves drew ~5 % more draws a frame than its off halves (their ms a frame
  was higher while their us a draw was lower). From here a change is kept on a clean pair at the same load as well.
  Clean runs of e65 with 530 off and with 534/535 off (cvars in the toml) to find what the clean runs lost.
- **`pgr4_const_push_empty_exit` (A/B 535):** a stage's float constants push with nothing to push (no group its shader
  reads pending, its literals the buffer's: ~40 % of the 1.65 M calls a 10 s) keeps the state the push's tail leaves
  and returns at once (the literal-run lookup's result, the counters, the stats call, the flag reads after it). Exact
  (the same fields written with the same values). Console e65 (38 cycles): -0.3 % a draw, within the noise, with
  ~410-730k calls a 10 s returned at once; kept (exact, it only leaves out work).
- **The clean runs with features off (e65, 2026-12-08 21:30-22:41, load_fit at 2,500 draws a frame):** compare toml
  30.7 / 30.28 ms (mean 30.49); `pgr4_ring_draw_runs` off (530) 30.75 / 31.79 (mean 31.27, +2.6 %);
  `pgr4_mesh_reprove_by_object` and `pgr4_const_push_empty_exit` off (534, 535) 30.37 / 31.39 (mean 30.88, +1.3 %).
  Both kept on. The runs drifted slower through the evening (the second of each pair ~1 ms slower), so one run is not
  enough to judge a 1-2 % change; e56 -> e65 is now level (30.55 against 30.49), not +2.5 %.
- **Two exact turn-offs in pgr4_switch_defaults.toml (e68; docs/render-thread-turn-offs.md's rule):**
  `sasrt_gpu_skip_cull_both` (0 cull-both draws skipped in all 8,597 windows of the 135 console logs kept: menus, loads,
  races, the DLC, the user's runs; its test was SasrtCullBothLocked, 0.37 % of the render thread in e65, a control packet
  read and both shaders' records a draw; off, such a draw is built culling both faces and draws nothing either way) and
  `renut_edram_stencil` (port 550, FF XIII-2's stencil histogram: no "[estencil]" line, taken or skipped, in any of the
  142 logs; its notes of every draw's colour and stencil writes, EsNoteColour and EdramStencilNoteDrawLocked, ~1.4 % in
  e65, serve only those passes).
- **The goal raised (the user, 2026-12-08 ~23:00):** a 20 ms render thread, then on to 15 ms, without PGO or LTO, working
  through the week. At 2,500 draws a frame that is ~8 us a draw, then ~6 (e65 clean: ~12.2 us, 30.5 ms).
- **In-run A/B read at equal load (scratchpad ab_fit.py):** each A/B line's two halves are points (ms a frame, draws a
  frame, on/off); ms = a + b x draws + c x on over the race's halves gives the feature's effect at the same draw count
  (the halves alternate every 5 s, so the evening's drift cancels). Read again: 530 -3.4 % (se 1.0), 532 -2.1 % (1.2),
  534 -1.1 % (1.2), 535 -0.2 %, 533 -0.6 % and -1.4 % (1.3-1.8). Clean single runs spread ~+-0.7 ms with the clocks
  fixed (CPU 1020, memory 1600 MHz, SoC 39-42 C), too wide for a 1-2 % change: the fit is the measure from here.
- **e67's census (reuse census and steady census, run cmp_e67_census):** fetch data uploads ~95k a 10 s, 25-30 % the
  same mask and words as one of the last 32 of their interval (pgr4_fetch_upload_memo, A/B 536, takes those); texture
  fills ~190k, ~27 % a set seen in the last 32 of the frame (a set memo would still check each slot's header and epochs:
  ~0.4 %, not built). Steady draws (75 %) 6.14 us, the others 18.73 us (their fill 4.67: ~10 % of the thread); the
  texture refresh (the frame's content check, ~650 textures a frame) 2.44 us a slot by the census, ~1.4 % by the
  profiler; mesh reproofs ~1,250 a frame, 0.9 us each (pgr4_range_proof_memo, A/B 537: submeshes share their buffers,
  so a range proven clean this interval is not proven again for the next submesh).
- **The render thread's frees:** the e67 census run's sampled stacks put every render-thread _free_r under
  CapturePool::Give (captures the pool does not keep are deleted there; the game thread makes new ones). The pool's
  made/deleted counts are now in the deltas' 10 s line without the census (compiled out on the Switch), to size it.
- **`pgr4_range_proof_memo` (A/B 537):** a mesh object's reproof by its own interval (534) takes a part's range as
  clean when the same range was proven clean this interval against an older interval: a mesh's submeshes are objects
  of their own over the same vertex and index buffers, drawn one after another, and each object's first draw of an
  interval proved the same pages again. Sixteen ranges, valid only for the interval they were proven in. Exact by the
  interval rule (a copy proven in an interval is current for the rest of it: ProveCopyRange checks proven_flush once).
  Built in e70 (e71 with the pool counters).
- **`pgr4_mesh_bind_words` (A/B 538):** a mesh object keeps its parts' copies' spans (buffer, offset, bytes) in a fifth
  line, and a hit binds those (the index view and BindWholeStreams' views) without reading the copies' records: one to
  four dependent misses a mesh draw (the index record's at once, the streams' after). A span changes only with its
  copy, whose drop raises g_mesh_gen (every object retired); under banjo_renut_whole_buffers_verify each hit's kept
  spans are compared with the records'. The table is 2.5 MB (320-byte entries). Built in e72.
- **Four series at once (12-08 ~23:30, runs void):** stopping a queued series with the tool's stop left its script
  running (Git Bash on Windows), so the queued e68, e69, e70 and e71 series all drove the console together; their runs
  are kept as *_void_2350. Cancelling a series now means killing its process tree by PID.
- **The night's batch (A/B 540, e74, 2026-12-09 ~01:00, one 600 s drive, 128 halves):** 533 + 536 + 537 (direct-
  mapped) + 538 switched off together: **-3.5 % at equal draws (-1.13 ms a frame, se 0.29 ms, ~3.9 standard
  errors)**, us a draw -3.2 %, +0.3 fps. Each alone was within its run's noise (e71: 533 -1.9 %, 536 +0.6 %, 537
  +0.7 % with sixteen-entry scans, each +-1.5-2 %). Verifies: 536 0 differ in ~70k (e71), 538 0 differ in ~1 M hits
  with the whole buffers verify (e72). Kept, all on. Lesson: exact skips too small to measure alone are measured
  together under one target, and over a longer drive (600 s: 128 halves).
- **e74's steady census (2026-12-09 ~01:20):** steady draws 70.8 % at 6.37 us (to the textures 0.55, was 0.80 in e67:
  533), the others 29.0 % at 17.46 us (their fill 4.39, spec + render state + key 2.24, binds and draw 2.99). Cases:
  texture refreshes 163k a 10 s at 2.43 us, fetch uploads 99k at 4.35 us (22k of them from 536's memo), mesh reproofs
  314k at 0.80 us, spec made 43k at 2.91 us and kept by words 165k at 0.66 us. The census's timers about double these
  against the profiler. The profile is flat: no line of FastDrawLocked above 0.5 % of the render thread.
- **The vertex conversion on the command stage (the user's one-off exception), looked at 2026-12-09:** the kick's
  range conversions are ~2 % of the render thread by the profiler (SwapWords, ExpandElement, CopyElementWords,
  TrackConvertedStream; the census: 129 ms converting a 10 s). The stage already submits each kick through a stage
  call (video.cpp StageKickCall), so a conversion call recorded before it would run in order there. The obstacle is
  the fence: the render thread writes the kick's fence when it reaches the fence item right after the kick
  (render_thread.cpp QueueFenceCompletion), and from then the game may rewrite the dynamic buffers the conversions read.
  Converting later needs either the render thread to wait for the stage at the fence item (526's form: no gain, fps
  -1.1) or the fence's completion moved to the stage after the conversions (the game then hears of it later: its fence
  waits may grow). Not started: ~2 % at best against that risk; sasrt_renut_kick_stream_copies (the game thread copies
  at the kick) would remove the obstacle but puts the copies on the game thread.
- **Not done, and why (2026-12-09):** the texture refresh's header decode skipped when its cards are clean (~0.2 %: the
  refresh's cost is the texture record's lines and the cards, not the decode); a memo entry's layout epoch to skip
  its transitions (the epoch moves at every layout change, dozens a frame); a texture-set memo (~0.4 %: each slot's
  header and epochs are still read); earlier prefetch of the mesh entry (tuning, not removal); SetSampleMaskLocked's
  skip (its read shares the line the fast path prefetches).
- **Ryujinx run e74v (2026-12-09 ~01:40, 600 s, every verify on: fast draw, snapshot deltas, fetch cache, whole buffers,
  persistent shared, fetch upload memo):** no verify found a difference; 538's kept spans checked ~300k times, 536's
  uploads ~8k, 537 took ~100k range proofs a 10 s and 533 skipped ~150k hand-over tests a 10 s with the whole-buffer
  and fast-draw verifies clean.

### Proposal, waiting for the user's word (2026-12-09): a lane for steady draws

Pure removal now yields ~0.2-1 % a change, each too small to measure alone (the night's four measured -3.5 %
together). The largest lever left that is not offloading or PGO is structural: **a lane for the steady draws** (71 %
of the race's draws: only geometry and constants changed since the draw before). FastDrawLocked evaluates every
section's change test for them (the targets and their hand-over, the shaders and declaration, the texture inputs and
headers, the bools, viewport, render state, spec, key and pipeline, the export tests), each a few loads and branches
that find nothing changed; e74's census puts those sections at ~2.1 us of a steady draw's 6.37 (census time; ~1.2 us
real). A lane taken when the chain's fields are geometry and constants only and one combined generation of the
globals those tests read (surface, texture, depth, layout, export, bind, list, prebuild, packet) is the draw before's
would do only the geometry, the fetch section, the constants' pushes, the stream and index binds, the draw and the
targets' write marks. Estimate: -0.6 to -0.8 us a steady draw, ~4-6 % of the render thread; part of that is fewer
instructions fetched, which the user counts as PGO's kind of gain, so it waits for the user's answer. Its check would
be banjo_renut_fast_draw_verify (each kept part derived again and compared) on Ryujinx, then an in-run A/B.
Sized again on the line bench (below, 2026-12-09 ~04:00): FastDrawLocked's own lines are flat (no line above 2 % of
its samples); the sections a steady draw only tests (the entry and chain tests, targets and hand-over, texture inputs,
bools, viewport, render state, spec, key, bind targets) hold ~45 % of its samples, but most of that is the non-steady
draws' real work in the same lines. The census's section times include its own ~20 timer reads a draw. A truer
estimate: 0.3-0.5 us a steady draw, ~2 % of the render thread.

### The line bench (2026-12-09)

**The yardstick:** every Tokyo run waits on the start line after the intro flyby (bench_tokyo.sh's 90 s, the car
still): the same scene every frame, ~2,832 draws, capped at 30 fps with the render thread at ~31 ms (not GPU-bound).
Its 10 s lines agree within ~0.05 ms (sd), against +-0.7 ms for whole driven runs. scratchpad line_bench.sh
NAME:BUILD... runs nav, then 220 s on the line (no drive), swapping builds on the card by renames only (a build the
card does not hold is put once); line_fit.py reads the static window (16 lines), line_prof.py its profile (the 10 s
reports placed by the render thread's summed busy time: the reports' windows are uneven), line_lines.py by source
line, line_ab.py an in-run A/B's halves on the line (530: -3.59 % from 4 pairs; 540: -3.71 %, se 0.19 %, from 5).
Note: the console's log clock runs ~76 s ahead of the PC's, so load_fit's "after the drive's start" took in ~7 lines
of the intro and the line.

**The old runs' static windows (us a draw on the line):** e65 10.91-11.02 (5 runs), e67 11.35 / 11.38, e74
11.10-11.19 (4 runs), the PGO+LTO build 8.11.
**Line bench, one session (03:45-04:11):** e66 10.874, e65 11.020, e74 11.203. e66 (no alignas on the cache records)
is not the regression (it reads faster than e65); the profiles' shares barely differ between e66, e65 and e74, and the
clocks (CPU 1020, memory 1600) and SoC temperature (45 C) are the same: a uniform slowdown. Every data symbol moves by
4-5 KB between builds (e66 -> e67: 118,550 of 118,673, by 4,096-5,248 bytes in groups) while the heap tables do not,
so which hot objects share the A57's 2-way L1 sets changes from build to build. A bisect of e66 -> e74 on the line
bench (04:15-05:00): **e67 11.543** (e66 and only pgr4_reuse_census, switched off: two cold calls behind a switch and
two 536-byte rings), e72 11.495, e75 11.223 (e74 with the alignas back: e74's own 11.203). So e66 -> e67 is +6 % from
where the build's code and data landed alone, and the night's changes (e67 -> e74) -2.5 %, as their A/B said. **The
layout lottery:** builds of the same emulation differ by up to ~6 % a draw; clean runs of two builds cannot judge a
change under that, so every change is measured by an in-run A/B (one binary, both halves the same layout). Fixing
the layout (hot code and data placed on purpose) is PGO's and LTO's kind of work: not done here (the user's rule). The
PGO+LTO build reads 8.11 us a draw on the line (-28 % against e74). (e70, 537's first form, reads 11.99: its render
thread over the 33.3 ms frame, 293 frames a 10 s; line_fit now takes lines of 280 frames or more, and draws a frame
within 0.6 %: after the lights go green the race clock's digits move the count by ~0.4 %.)

### The Begin*Vertices draws (2026-12-09)

**What they cost:** PGR4 draws 60-100 a frame with Begin/End vertices (the line: ~59, the race ~99; 17,800-29,000 a
10 s), in runs of ~11. Each is captured at its End as a whole device copy narrowed to its shaders' constants
(CaptureDeferred: 2.7 KB copied on the game thread) outside the delta chain: the render thread's fast path makes that
draw with every chunk and field marked changed, and the chain draw after a run again (its number does not follow).
- **`pgr4_chain_resume` (A/B 541), off:** the render thread compared each whole copy's 39 read chunks with its copy of
  the chain's device and marked only what differed (the chain's next draw: its own and the copy's). Exact (a verify
  under banjo_renut_snapshot_deltas_verify checks every marked set against the true difference). The line bench A/B
  (e77, 39 static pairs): **+0.84 % (+0.266 ms a frame, se 0.024)**: ~8,900 copies measured a 10 s half but only ~790
  chain draws resumed (the runs), each copy differs from the 3D chain's device in most fields (little narrowed), and
  the compare read 39 lines the game thread had just written (~4.5 us a copy). Kept in the code, off.
- **`banjo_renut_deferred_chain` (the base's, off since package 36q) for PGR4, A/B 543:** a Begin*Vertices draw is a
  chain delta, made under the chain's lock at its End and queued by the next hook's flush before any other draw of the
  device. It was turned off for N&B, which draws on two devices from two threads (a draw of the other device between
  a delta and its queueing put the delta on the wrong device); blur-nx #51 since makes any other device's draw a whole
  capture while such a delta waits. PGR4 draws on one device from one thread ("drawing since the start: 1 devices").
  The game thread then copies a delta (~300 bytes) instead of 2.7 KB, and the render thread gets an ordinary chain
  draw. Made A/B-able (543's off half captures whole as before, decided where the draw is captured; the flush takes
  the chain's lock for either kind while the key is on). Built in e78. **The line bench A/B (e78, 39 static pairs):
  -0.95 % (-0.295 ms a frame, se 0.019)**, whole copies down to the off halves' ~9,200 a 10 s; the race draws ~1.7
  times as many. Ryujinx run e78v (every verify on): 0 differ in every window but the first (boot: 4,414 draws checked,
  15 differ, all at +12191, a byte of the device's own declaration, 02 rebuilt against the device's 01): a write no
  mark named, which the marked delta (MarkedDelta / MarkedStage: the chunks the setters marked or the game's code
  tagged, the rest compared only at the periodic check) missed and the whole copy had taken. e79: a Begin*Vertices
  delta compares every read chunk with the shadow (the check's compare, forced: g_capture_full_check), the work the
  whole copy's 2.7 KB copy did on the game thread. Ryujinx run e79v (every verify on): 8.45 M draws checked by the
  deltas' verify, 0 differ, boot included; 0 whole copies left. On in pgr4_switch_defaults.toml from e80 (commit
  2d15bdc4); the base's default stays off (its other games). The driven race's A/B (e80, 600 s, 127 halves, ab_fit at equal
  draws): 0.00 ms (se 0.26 ms, ~0.9 %): too wide to see the line's -0.95 %, no loss.

### The draw path's switches (2026-12-09)

**What the profile says:** the line bench's e74 profile, every render-thread sample named by its innermost inlined
function (scratchpad inner_all.py): **6.1 % of the thread's samples are on reads of fixed switches** (Latch 0.81 %, the
GPU round's On 0.52 %, gpu_profile::Timed 0.32 %, the census scopes 0.39 %, then ~45 functions of the form `static const
bool on = REXCVAR_GET(key); return on && g_ab_off_plain != N;` at 0.03-0.29 % each). Those functions' statics (value
and guard) lie one to a line over ~11 MB of the data segment (e74: ChainWordFieldsOn at line 1874138, TileTwinsDiagOn
1906148, StageSwapOn 2200807, RsKeyWordsOn 2224866, ...): a draw reads each once, and the draw's own footprint (the
mesh table, the captures, the upload ring) has pushed it out of the 2-way L1 and often the L2 by the next draw.
- **`pgr4_draw_switch_table` (A/B 544):** 37 of them (every one with samples, render-thread or key-only) answer from
  one 128-byte table, a byte each (0 not asked in this A/B half, 1 off, 2 on), filled by the function's own body at its
  first call in a half (DrawSwitchFill) and cleared at each A/B switch (AbApply, after the GPU round's answers): two
  lines for all of them. The same answers; A/B 544's off half stores nothing (each read its own static, as before,
  plus the table's byte). Latch() (already one struct), the GPU round's table and gpu_profile's flag stay as they are.
  **The first A/B was no measurement** (e81, 41 pairs: on-off -4.17 ms = -11.5 %): the fill was a call out of the file,
  so the off half paid a call at every switch read (36.3 ms a frame against the usual ~31.5) while the on half (11.21
  us a draw at 2,867 draws) was no faster than e74. e82 makes the fill inline, its switch a byte of the table itself
  (kDsTableOn, set in LatchTuning): the off half is then the old reads and one load of the table's line. Lesson: an
  A/B's off half must cost what the code before it did, not more.
  **Measured (e83, the hint gone, 39 static pairs): -4.34 % (-1.49 ms a frame, se 0.024 ms).** The off half still pays
  the table's byte and the fill's check at each switch read on top of the old reads (~40 a draw: perhaps 1-2 % of it),
  so the gain is ~2-4 %; the clean e82 run's profile agrees (the converted switches' samples 2.9 % -> 0.8 %). e83 as a
  whole reads 11.57 us a draw in that run's on halves, e82 11.02 clean: the layout spread between the two builds. Kept.
  Ryujinx run e83v (every verify on, 360 s): 3.29 M draws checked by the deltas' verify, 0 differ, no verify warning.
- **The table's second batch (A/B 546, e84):** 59 more switch functions of draw.cpp of the same pure form (a key, the
  A/B half, other pure switches; every caller of the two that take the half passes g_ab_off_plain) read from the hot
  path (FastDrawLocked, DrawStateLockedInner, the stream, index and range lookups, BindTargets, the pushes) or seen in
  e82's profile (ClipPlaneKeptOn, LiteralGroupsKeptOn, Fetch3DKeptOn, MeshTwoWayOn, FillFirstPassSkipOn,
  TexSlotChunksOn, ConstEmptyExitOn, MeshReproveByObjectOn, SpecBoundOnlyOn, ...): 96 switches in the table, ids
  37-95. The recording's (game-thread) switches are left out. A/B 546's off half stores none of the second batch.
  **The line bench A/B (e84, 500 s, targets 544 and 546 in turn): 544 (the whole table off) -3.97 % (se 0.10 %), 546
  (the second batch off) -1.12 % (se 0.08 %)**, both with the off half's own check at each read (so somewhat less in
  truth). Kept. **The driven race (e84, 600 s, 128 halves, ab_fit at equal draws): 544 -1.69 ms a frame (se
  0.29 ms) = -5.2 %**, the off half's check again included. The run's halves together read 31.88 ms at 2,500 draws
  (e74's three clean runs 30.98): across builds the layout spread still hides a few percent either way.
- **The third batch (A/B 547, e85):** the hot functions' own local switch statics (FastDrawLocked's cfg as one byte:
  1 | on << 1 | draw_log << 2 | census << 3 | verify << 4, its whole_verify and shadow_census; MeshObjectHit's
  whole_verify; WholeGeometryTry's banjo_renut_whole_buffers; FillTextures' defaults_copy, objects_verify and
  skip_verify; PushFloatConstants' literals_resident; BindStreams' stream_mask; UploadVertexFetchData's fetch_lead and
  verify; SetSampleMaskLocked's), each a const from PGR4_DRAW_SWITCH_LOCAL (a lambda of the same table read, its own
  static only on a miss), and EdramCarryOn and sasrt_renut_depth_restore (DepthRestoreSw at draw.cpp's three sites):
  111 table entries. **The line bench A/B (e85, 440 s, 41 static pairs at 2,864 draws): -0.91 % (-0.305 ms a frame, se
  0.021 ms)**, the off half's check at each read included. Kept. e85's run as a whole: 33.53 ms a frame, 11.71 us a draw
  (e84's: 33.48, 11.66: the same within the layout spread).
- **The fourth batch (A/B 548, e86):** the latched structs' switches still read at every draw, found by naming each
  Latch, Ult, atomic-load and ActiveBackend sample's caller (scratchpad inner_up.py on e84): IsDeko3D at draw.cpp's 50
  sites (IsDeko3DSw), the GPU round's kRt3DepthBiasFields and the host batch's kWholeRepeat and kPipelineTwoWay at their
  hot sites, six Latch() accessors (cpu_memos, store_cards and its verify, diag_gpu_shaders, push_constants and its
  verify), two Ult() ones (const_nan_flush, dmc_wide_alpha) and queued.cpp's deltas_verify, capture binding reset and
  chain constants, through DrawSwitchValue (the table's byte, else the value as before). Each was its own line, most
  behind a GOT entry. **Line bench (e86, 600 s, three targets in turn): -1.63 % (se 0.07 %).** Kept.
- **`pgr4_spec_held` (A/B 549, e86):** the spec keep the draw before found holding (or made) taken as holding without
  its test (sk_holds: ten compares and the targets' colour words, an out-of-line lambda at every fast draw, 0.75 % of
  e84's thread) when none of its inputs changed: the same keep and spec generation (ForgetSpecKeepLocked now moves it),
  shaders' entries, depth-only answer, targets, instancing, bound-fetch flag, A/B word, colour mask and dims epoch. The
  words the answers read keep their own test. Ryujinx e86v (every verify, 360 s): ~140k of ~150k fast draws a 10 s
  held, 0 failed the test, 0 draws differ. **Line bench: -0.93 % (se 0.05 %).** Kept.
- **The aliased-colour guard (A/B 550, e86):** SsasrAliasedColorWinsLocked (out of line) called only with the depth
  restore on, its own first test; PGR4 runs without it, so the call returned at once at every depth-writing fast draw
  (0.47 % of e84's thread). **Line bench: -1.10 % (se 0.09 %).** Kept. (More than the call's samples: an out-of-line
  call in the middle of the draw's bookkeeping also costs the registers it clobbers.)
- e86 as a whole: 33.42 ms a frame on the line at 2,832 draws (11.80 us a draw), its halves mixed.
- **e88's three (line bench, 600 s, three targets in turn):** **553** (FastForceFields, which read its window list's
  guard and bounds at every fast draw to find it empty, asked only when banjo_renut_diag_fast_force names a window):
  **-0.52 % (se 0.05 %), kept.** **551** (`pgr4_step_inputs_kept`: the kept spec answers' texel step words made again
  only when their 2D words or heights moved): +0.17 % (se 0.05 %), only ~9.5k kept a 10 s: **off by default.** **552**
  (`pgr4_memo_bind_gen`: a texture memo entry's binding epoch by a generation stamp in its depth_epoch, no bucket
  reads): +0.12 % (se 0.04 %) although ~207k epochs a 10 s were answered by the stamp: the stamp's store into each
  entry (a line dirtied, written back later) costs more than the two bucket loads: **off by default.** Both exact
  (Ryujinx e87v: 0 draws differ, 552's verify 0 differ in 478k). e88 as a whole read 34.5-35.0 ms on the line: the
  layout spread again (e86: 33.4).
- **The sixth batch (A/B 555, e90):** FastDrawLocked's entry test reads the traced frame's flag and g_dump_fetch only
  when a resolve trace, an S4 frame capture or a stream dump is configured (FdlDiagAnySw), its trace count likewise;
  the depth restore's switch before the write sequence's global (off for PGR4); the workload counters' switch
  (deadpool_switch_profiler_counters) and RrNoteDraw's two statics through the table.
- **e91's four (line bench, 720 s, four targets in turn; e91 as a whole ~36 ms a frame, a slow layout):** **555
  -1.51 % (se 0.07 %), kept.** **556** (RunRingDraws asks for the ring run's lines 1-3 at its start: the drawing thread
  wrote them, a cross-core miss each when the loop first read an entry there): **-0.34 % (se 0.09 %), kept.** **557**
  (the capture give-back's two pool switches through the table, filled only by the render thread; PagesClean reading
  the steady census' table byte instead of FastDrawLocked storing g_cards_census at every draw): **-0.15 % (se
  0.07 %), kept.** **554** (the fifth batch: the counts switch at every counter, gpu_profile::Timed mirrored into the
  table at each BeginList, the repeat ring's GPU-round answer, ExactStreamsOn / DepthHandOverSampledOn / BoolSpecOn at
  draw.cpp's sites): **+0.31 % (se 0.09 %): taken out** (which part cost is not known; the Timed mirror's store at each
  list, the only store into the table outside its fills, is the likeliest).
- **`pgr4_spec_table` (A/B 558, e92):** the spec answers kept for each state in a 256-entry table indexed by its
  shader entries, bound-fetch flag and instancing (one probe; 491's search of nine lost): a draw whose current keep
  does not hold takes its state's slot when the keep's test and its words' compare hold, else makes the answers there.
  Ryujinx e92v: ~7k a 10 s from the table against ~1.5k made in it, 3.9 M draws checked, 0 differ. **Line bench (e92,
  600 s, two targets in turn): -1.19 % (se 0.07 %).** Kept.
- **`pgr4_spec_stamps` (A/B 559, e92):** a fast pipeline cache entry notes the spec keep and its answers' number
  (SpecKeep::answers_gen) its key's spec part agreed with; a lookup with the same skips that part's compare (lines of
  the 472-byte key). **-0.61 % (se 0.06 %).** Kept.
- **`pgr4_key_spec_by_keep` (A/B 560, e93):** pgr4_key_spec_kept's test by the keep and its answers' number instead
  of the global spec generation's line. **Line bench (e93, 480 s, alone): -0.10 % (se 0.05 %).** Kept (exact, one
  global line fewer a draw).
- **The bulk copies' compare-and-swap and the card groups (2026-12-09, a fix):** cpu/banjo_hot_prelude.h's
  REX_GUEST_CAS_C (358 compare-and-swaps in 129 bulk copies) zeroed its own page's card with a plain byte store and
  left the card's group set: with pgr4_card_groups on, Renut reads the groups first, so that page read as clean and a
  stale vertex or index copy could be drawn. rex_card_clear_ now zeroes both (the group after the card, behind a store
  barrier), as every other card writer did; the non-default BLUR_CARD_RUN_ALL_PAGES run macros use it too.
  Ryujinx e94cards (banjo_renut_store_cards_verify on, 420 s): 0 copies and 0 textures changed under clean cards in
  35 reports (~100k copies a 10 s proven by their cards, ~140k checks by the groups), 4.26 M draws checked, 0 differ.
- **e95's four (line bench, 720 s, four targets in turn):** **561** (the fetch section's spec-line snapshot of
  g_sc_dirty and screen_space, and the narrowing after it, only when the section runs: it is skipped at ~88 % of the
  line's draws): **-1.40 % (se 0.09 %), kept.** **564** (DeviceForDraw's three census switches from one byte of the
  table, a guarded static before; ImmediatePacketKeysOn from the table asked before g_immediate_key.valid's line at
  every draw, PGR4 running without host packets): **-1.40 % (se 0.07 %), kept.** **562** (the six epochs FastDrawLocked
  compares made EpochVars that also move one combined g_render_epoch; a draw finding it where the draw before left it
  skips the six loads): **+0.42 % (se 0.07 %): taken out**: the six sit on two lines already (L1 hits), and the stamp's
  own tests and its upkeep at every epoch write cost more. **563** (the slots' dims epoch through the same stamp, no
  call into video.cpp at every fast draw): -0.77 % (se 0.09 %), but it rests on 562's stamp, and without it what
  remains is a call into another file left out, LTO's kind of gain: taken out with 562.
- **e98's two (line bench, 2026-12-09 12:42-12:51, two targets in turn; Ryujinx first: 3,544,367 draws checked, 0
  differ):** **565** (pgr4_memo_match_first: the texture memo's 4-way lookup finds the match by the ways' first lines
  and reads the victim's frame only on a miss): **-0.31 % (se 0.08 %), kept.** **566** (FillTextures' slot-skip test
  by FastSlotFx()'s fixed address, no g_skip_fx store at every fast draw): **-0.58 % (se 0.07 %), kept.** The run as
  a whole: 32.17 ms busy at 2,837 draws a frame (e95's A/B run: ~35.9 ms at the same load).
- **The 10 s report's counters (A/B 545):** the same profile put ~7.9 % of FastDrawLocked's own samples (~2.4 % of the
  thread) on counter updates, most of them counts only a *Report function reads (g_fast_draws, g_kept_unhanded,
  g_fetch_none_kept, g_tex_fields_narrowed, ...), each its own global. 145 such counters in draw.cpp (found by script:
  every other use a declaration or a *Report function; none of a generation, sequence, epoch or stamp, none another file
  reads, none of a verify) count only with Latch().counts (DiagCountsOn: PGR4_COUNT, PGR4_COUNT_ADD), as the base's
  Count* helpers already did: the release (log_level "off") counts none of them. A/B 545's off half counts none (the
  release's saving, measured with the logs on, which the 10 s lines need). The line bench A/B (e82, 21 pairs): counting costs **+0.17 % (se
  0.07 %)**, but the gate's own checks (a Latch line and the A/B word at each of ~150 sites, in both halves) took 0.53 %
  of the clean e82 run's samples (DiagCountsOn): more than the counts they skip. **Taken out in e83.** Counting is
  cheap; the next form would be the counters in one block of lines, if 544's table shows that pays. In the same run 544 read -4.0 ms again with its off half 34.7 ms
  against 545's 30.8: the switch functions' old path sits out of line ([[likely]] on the table's answer), so the off
  half jumps to cold code at every switch read, which the old inline statics never did. 544 is judged instead by the
  profile's share of samples on switch reads (e74: 6.1 %) in a clean e82 run.

### The inlining pass (2026-12-09, e100-e101)

The user (~12:40): "I'm not against you inlining things on purpose actually new rule you can do it, keep on cutting
render thread time but please still focus on genuine cuts as well" (PGO and LTO builds still only on the user's word).
Why it was needed: FastDrawLocked grew past GCC's inlining budget for one function (large-function-growth), and GCC
then left small `inline` helpers out of line, one by one, as the function grew: e82 inlined switch functions that e98
called (17 of draw.cpp's 96 table switches, EdramCarryOn and KeySpecKeptOn among them at every draw), and the inlined
ones carried their function-local static's guard code into FastDrawLocked. No in-run A/B can measure a compile-time
change: the profiles' shares on the calls taken out, and clean line runs, are the measure.

- **e100:** PGR4_SWITCH_HOT(NAME, ID) (banjo_renut_tuning.h): a switch as its table answer, always inline (a byte load
  and a compare), and NAME_slow_, cold and out of line, the old body (its static and its fill); 91 of draw.cpp's
  switches, 5 of queued.cpp's and surfaces.cpp's, the header-declared ones (DrawKindsCensusOn, UnleashedCensusOn,
  IlomiloClipDisableOn, Clamp7e3On), and three statics put in the table (EsOn, 0.48 % of the thread in e95; halo3's
  LoopConstantsOn; batch 8, no A/B of its own). The stage census' Scope compiled out to an empty class with
  RENUT_DIAG_CENSUS_OFF (its destructor was still called out of line to test its false member: 0.16 % + 0.22 %
  inline). PrebuildEpochLocked (0.25 %), CountDrawSource (0.19 %) and SetReplayStackHeaders (0.20 %) inline in their
  headers. FastDrawLocked: 52,004 bytes in e98, 49,528 in e100.
- **e101:** Video::TextureSlotDimsEpochLocked inline (a global counter that never resets; 0.24 % in e98; 563's -0.77 %
  was this call left out by another route), and always inline: SetViewport (1.69 % in e98, two callers),
  SetSampleMaskLocked (0.51 %), SetIndexBuffer (0.43 %), SetShared (0.35 %), Deko3DRefreshPipeline (0.36-0.44 %); the
  surface and texture transitions' already-there test inline, the transition out of line.
- **e102:** the record stream's write cursor moved from the Recorder's members to banjo_renut_record.h (g_emit, with
  EmitInline and EmitDone), so the render thread's hot pushes emit inline: the raw constant push's begin and end,
  PushUniform, SharedLinesWritten, BindFetchData (~1.4 % of the thread in e98 as calls into banjo_renut_record.cpp);
  a full chunk goes out through EmitSlow, cold. SetLoopConstants always inline (0.27 %). pgr4_steady_census compiled
  out with the stage census (RENUT_DIAG_CENSUS_OFF, the Switch's default; a BANJO_SWITCH_DIAG_CENSUS build has both):
  FastDrawLocked's ~20 timer sites were each a branch out of line and back with it off, as GCC laid them out.
- **Where e98's time went against e82 (clean line runs, ms a frame at ~2,835 draws):** e82 31.19 ms, e98 32.13 ms,
  although the in-run A/B wins since e82 add up to ~-13 %. By function: TextureMemoSlot +0.31 (inlined in e82, a
  call in e98), SetViewport +0.26, SpecInputsSame +0.14 (558's, out of line by design), SetSampleMaskLocked +0.12,
  KeySpecKeptOn +0.10, TextureSlotDimsEpochLocked +0.08, PushSharedConstants +0.35 (its end: the census scope's test
  and the counter), MeshObjectHit +0.40 against WholeGeometryTry -0.49 (code moved between the two). The A/B halves
  of one build share these costs, so no in-run A/B saw them: the inlining pass is aimed at exactly this.
- **e101 clean (line bench, 2026-12-09 13:19-13:23, the compare toml): 28.65 ms busy at 2,830 draws a frame, 10.12 us a
  draw** (e98: 32.13 ms, 11.33 us; e82: 31.19 ms, 11.0 us). Ryujinx e101v: 3,629,202 draws checked, 0 differ. Against
  e98 by function (ms a frame): the calls taken out (SetViewport -0.50, TextureMemoSlot -0.31, SetSampleMaskLocked
  -0.23, Deko3DRefreshPipeline -0.15, TextureSlotDimsEpochLocked -0.12, KeySpecKeptOn -0.10), PushSharedConstants
  -0.26, FillTextures -0.32, FastDrawLocked's own -0.43; MeshObjectHit is now inlined into WholeGeometryTry (the two
  +0.33 together) and CapturePool::Give rose +0.36 (unchanged code: A/B 570 is aimed at its capture line). Part of
  -3.5 ms may be the layout lottery; the calls that are gone are not.
- **567 on e101 (line bench, 13:31-13:40, 54 pairs):** the vertex shader's texture sampling kept with the fast state:
  **-0.30 % (se 0.05 %), kept.** The run: 28.61 ms busy at 2,832 draws a frame (the clean run's 28.65).
- **e102 (Ryujinx e102v: 4,017,001 draws checked, 0 differ; clean 13:56-14:00): 28.05 ms busy at 2,831 draws a frame,
  9.91 us a draw** (e101 28.65). **568** (pgr4_page_serial_supers: each 256 pages' newest serial, 2 KB, read before the
  16-page groups' by PagesCleanImpl's card-groups path; the line bench, 55 pairs): **-0.55 % (se 0.05 %), kept.**
- **e103 (Ryujinx e103v: 2,417,525 draws checked, 0 differ; the line bench 14:30-14:41, two targets in turn):**
  **569** (`pgr4_memo_set_second_lines`: the texture memo set's prefetch asks for each way's second line too): **+0.11 %
  (se 0.07 %): off by default** (four more prefetches a slot cost more than the hit test's wait). **570** (the
  give-back's sizes read with the capture's flags before the draw, handed to Give): **-0.17 % (se 0.06 %), kept.** The
  run averaged ~28.95 ms busy, ~1 ms above e102's runs: e103's always-on change is TextureMemoSlot's hit search inline
  (TextureMemoSlotHot); e105's clean run (e103 + e104 + 571) says whether that or the layout moved it.
- **e105 (e103 + e104's inline compares and EDRAM-stencil test + 571; Ryujinx e105v: 3,073,549 draws, 0 differ):**
  clean **28.35 ms** at 2,838 draws a frame (9.99 us a draw): e102 + 0.3 ms, with 569 on and its prefetch function
  turned into a call (+0.20 ms; e111 puts both right). memcmp fell 0.16 -> 0.01 ms a frame. Give and
  WholeGeometryTry move by 0.3-0.7 ms between builds with no code change of theirs: the layout. **571**
  (`pgr4_profile_mark_kept`, the GPU profile's label marked without binding the targets again; the line, 54 pairs):
  **-0.13 % (se 0.05 %), kept.**
- **e107 (e106's 572 + 573; Ryujinx e107v: 3,690,931 draws, 0 differ; the line, 15:30-15:41, two targets in turn):**
  **572** (the render thread's given-back list on its own cache line, away from the game thread's chain_taken_):
  **-0.24 % (se 0.16 %), kept** (noisy, the right side). **573** (`pgr4_chunk_field_one`: a delta chunk's one field
  from a 512-byte table): **-0.23 % (se 0.08 %), kept.** The run averaged ~27.9 ms busy at 2,835 draws a frame.
- **e111-e113 (built, measured as e113):** 569 off by default and PrefetchTextureMemoSet4 always inline (e111);
  memo_on_objects always inline, CountCards inline, the content check's interval read directly (e112);
  DrawStateLockedInner's first tests (the draw-state keys' read with the cull-both key, kDsCullBoth; the inert draws'
  gpu_round answer, kDsInertDraws) from the switch table, whose lines are warm by then: their own lines missed L1 at
  most draws (0.37 % + 0.14 % in e105) (e113).
- **e113 clean (Ryujinx e113v: 3,347,311 draws, 0 differ; the line 15:59-16:04): 29.01 ms busy at 2,834 draws a
  frame, 10.24 us a draw**, against e102's 28.05 although e113 holds every A/B-kept change since (568, 570-573) and
  more calls taken out. By function: FastDrawLocked +1.09 ms (0.34 of it the code moved into it: same_inputs/answers,
  SetUserClipPlane's head), Give +0.29, WholeGeometryTry +0.63; the calls taken out and memcmp fell as meant. The
  clean runs of these builds spread ~1 ms (e101 28.65, e102 28.05, e105 28.35, e113 29.01, the A/B runs' averages
  27.5-29.0) with per-function swings of 0.3-1 ms that follow no code change: the layout lottery of the A57's 2-way
  L1. Only the in-run A/Bs measure single changes; the clean runs are markers. One cause seen: g_prebuild_epoch (read
  at every fast draw, written by the prebuild workers) moved in e100 onto the pipeline map's line: alignas(64) now.
- **Old prefetch A/Bs measured again on e113 (the line, 16:09-16:25, 900 s, three targets in turn, ~29 pairs each):**
  **177** (the shader change's prefetches): +0.04 % (se 0.06 %), neutral. **178** (the fast path's texture slots',
  kept slots' headers' and pipeline entry's prefetches; its off half leaves FillTextures to ask for the slots' lines in
  its own first pass, A/B 516's rule): **the prefetches cost +1.69 % (se 0.04 %)**: the off half is the new default as
  **574** (`pgr4_fast_prefetches_late`, e114; 574's off half puts them back). **465** (the index buffer header asked for
  as the fast path starts): **-0.79 % (se 0.05 %)**, still paying, kept. Since the inlining pass the fast path reaches
  FillTextures much sooner, so prefetches issued at its start no longer have time to land and only crowd the miss
  queue; FillTextures' own pass, just before the reads, does better.
- **Three more measured again on e113 (16:33-16:49, 900 s, ~29 pairs each):** **463** (mesh reproofs' copies and cards
  prefetched) -0.05 % (se 0.05 %); **466** (the render ring's next-item prefetch) -0.20 % (se 0.05 %); **556** (the ring
  run's later lines at its start) **-0.81 % (se 0.05 %)** (-0.34 % in e91): all three still pay, kept.
- **575 and 576 (e115):** the mesh object's prefetch asks for the four lines a hit reads, not line 3 (the guest
  ranges, read only for a new interval's proof) (`pgr4_mesh_prefetch_hit_lines`); the targets' write counters are not
  prefetched at the texture section (`pgr4_target_writes_prefetch_off`): both ungated prefetches before.
- **e115 (Ryujinx e115v: 3,885,794 draws, 0 differ; clean 17:04-17:08): 28.06 ms busy at 2,834 draws a frame, 9.90 us a
  draw** (e113 29.01). The line, 900 s, three targets in turn (~28 pairs each): **574 -2.39 % (se 0.04 %), kept**
  (178's off half as the default: the largest single gain of the day after the inlining pass). **576 -0.85 % (se
  0.04 %), kept.** **575 +0.57 % (se 0.05 %): off by default** (the guest ranges' line is worth asking for).
- **e116: three more ungated prefetches under A/B, each left out by default:** 577 (RunRingDraws' next-draw capture and
  delta lines), 578 (WholeGeometryTry's index buffer header prefetch right before its own loads; 465's at the fast
  path's start stays), 579 (the literal runs' arrays at a shader change).
- **501, 506, 516 measured again on e115 (17:38-17:53):** 501 +0.01 % (se 0.03 %; a no-op since 574 left out the
  pass it gates), **506 -0.60 % (se 0.16 %), kept**, **516 -0.63 % (se 0.04 %)** although its halves run the same code
  since 574 (g_fill_prefetched is never set): every one of its pairs -0.12 to -0.27 ms. **A bias of the in-run A/B
  found:** the fast pipeline cache's set index hashed `misc`, which carries the A/B word (bits 16 up), so each
  target's off half had a set layout of its own with conflicts of its own; 516's happened to cost 0.18 ms a frame,
  501's nothing. Every A/B since the A/B word went into `misc` carries such a target-number bias of up to ~0.6 %:
  results under ~0.7 % (560, 565-567, 570-573, 576...) are uncertain, though each of those is exact and costs nothing
  measurable either way. e117: the set from `misc & 0xFFFF` (an entry still compares the whole misc, so pipelines
  never cross halves; with no A/B running nothing moves). Null targets (no code reads them) calibrate from now on.
- **e116 (Ryujinx e116v: 2,515,567 draws, 0 differ; the line 18:06-18:22, before e117's fix):** **577** (the ring run's
  next-draw prefetches left out): **+1.94 % (se 0.05 %): put back** (a whole draw ahead, they land in time). **578**
  (WholeGeometryTry's index buffer header prefetch left out): +0.16 % (se 0.15 %): put back. **579** (the literal runs'
  arrays not prefetched at a shader change): -0.56 % (se 0.05 %), left out for now; inside the bias above, to be
  measured again on e117+. (e118: 577 and 578 as before, their A/Bs' off halves leaving them out.)
- **Calibration on e117 (18:28-18:45; targets 516, 998, 999 in that order, none of them read by any code, 516's gate
  dead since 574):** **998 +0.03 % (se 0.03 %), 999 +0.15 % (se 0.15 %), 516 -0.58 % (se 0.04 %).** So the cache fix
  took out a general bias (nulls read zero), but 516 still reads -0.6 % in its third run, first in the cycle here,
  third on e115: it is not the slot in the cycle. No code reads the A/B word as 516 (searched: every reader compares it
  with other numbers; the GPU round's targets end at 210, host_batch's start at 230). Not found yet. **Until it is:
  single A/B results under ~0.6 % are not evidence** (560, 565-567, 570-573, 579's -0.56 %); 465's -0.79 %, 556's
  -0.81 % and 576's -0.85 % are borderline; 574's -2.39 %, 178's +1.69 % and 577's +1.94 % stand. Each A/B run now
  carries a null target.
- **Where 516's -0.6 % came from (the same e117 run):** not the 10 s report (516's pairs read -0.12 to -0.17 ms whether
  the report fell in their on half, their off half or neither). The six 5 s slots of the cycle (516 on/off, 998 on/off,
  999 on/off, all the same code) averaged 28.71, 28.84, 28.78, 28.83, 28.87, 28.82 ms: the cycle's first slot, after the
  last target's off half, ran ~0.1 ms faster, and with the order fixed (on, then off; the targets always in the same
  places) one target's on half always had it. **e120: `pgr4_ab_balance` (on):** every other pair runs its off half
  first and the targets' order turns by one each round (the halves' stats kept by on/off, not by half), so a place in
  the cycle favours no target and no half. e120's first run: 516 against null 997.
- **e119 (Ryujinx e119v: 1,853,397 draws, 0 differ):** 580 (`pgr4_kept_headers_prefetch`): the kept texture slots'
  guest headers asked for at the fast path's start again (574 left them out; a steady draw compares them, the fast
  path's most sampled line in e115, 0.77 %).
- **e119's A/B (the line 19:14-19:30, the old fixed order; its log rotated at 5 MB, read from both parts):** **580
  +1.68 % (se 0.04 %): off by default** (the kept headers' prefetch costs, as 178's did); **579 -0.07 % (se 0.04 %)**,
  neutral (its -0.56 % on e116 was the bias), left out; **null 999 -0.65 % (se 0.04 %)**, third in the cycle: the old
  order's bias once more, on a target no code reads. e119 clean: 28.19 ms. (The bench script now fetches a long
  run's rotated log parts too: scratchpad lb_run2.sh.)
- **The balanced A/B checked (e120, the line 19:37-19:50, 516 against null 997):** **516 +0.20 % (se 0.16 %), 997 +0.01 %
  (se 0.08 %)**: both zero within their errors, where the fixed order had read -0.58 % and -0.65 % for such targets.
  From here every A/B runs balanced and carries a null target. (That run averaged 27.0-27.1 ms busy a frame.)
- **e121 (e115 + 575 off, 577/578 on, 579/580 off, the cache fix, the balanced A/B): clean 27.32 ms busy at 2,867
  draws a frame, 9.53 us a draw** (20:03-20:07; e115 9.90 us). Against e115: FastDrawLocked -0.74 ms, RunRingDraws
  -0.20. **The borderline ones measured again, balanced, with a null (20:15-20:34, 1,200 s, ~29 pairs each):** **465
  -0.21 % (se 0.09 %)**, **556 -0.33 % (se 0.08 %)**, **576 -0.39 % (se 0.09 %)**, all kept; **null 998 +0.01 % (se
  0.08 %)**. The fixed order had read them -0.79, -0.81 and -0.85 %: ~0.4-0.6 % of each was its place in the cycle.
- **581 (`pgr4_texture_memo_16k`, e122):** the texture memo as 4,096 sets of four (16,384 entries, 2 MB). On the line
  (e115's 10 s lines) ~1,265 slots a frame: 36 % by the slot's last answer, 61 % by the memo, 2.4 % bound (~30 binds a
  frame, each ~10-20 us); of the binds ~15 a frame missed for "another entry": with ~1,000 textures in 2,048 sets a few
  sets hold five or more, and the oldest-frame victim then evicts each of them every frame. The off half indexes the
  first 2,048 sets as before.
- **e122 (Ryujinx e122v: 2,478,285 draws, 0 differ; the line 20:49-21:05, balanced, 900 s):** **581 -0.13 % (se 0.09 %)**,
  kept (exact; that run's memo missed for another entry ~4 times a frame, not e115's ~15: the count moves from run to
  run); **506 -0.32 % (se 0.08 %)**, kept; **null 999 -0.07 % (se 0.09 %)**. The run averaged ~26.9 ms busy a frame.
- **582 (`pgr4_mesh_objects_16k`, e123):** the mesh objects as 8,192 sets of two (16,384 entries, 5 MB): on the line
  ~46 objects a frame were made again ("other keys or none" ~14,700 a 10 s): ~2,000 meshes a frame in 4,096 sets of
  two leave dozens of sets with three or more, which evict each other every frame (each such draw down the old
  geometry path). The off half indexes the first 4,096 sets as before.
- **e123 (581 and 582 on): clean 26.29 ms busy at 2,830 draws a frame, 9.29 us a draw** (21:16-21:20; e121 9.53 us).
  **Its balanced A/B (21:25-21:42, 900 s, ~28 pairs each): 582 -0.69 % (se 0.10 %)**, kept; **581 -0.73 % (se
  0.09 %)** (e122's run read -0.13 %: together, kept); **null 998 +0.02 % (se 0.09 %)**. The bigger tables' footprint
  (5 MB of mesh objects against the A57's 2 MB L2) did not cost: a frame touches the same entries either way.
- **583 (`pgr4_chain_fields_skip`, e124):** with the words' fields on, DeviceForDraw still worked out each delta's
  chunks' fields (ChainFields, a table load a changed chunk) and then overwrote them; they fed only the 10 s line's
  "fewer fields than their chunks" count, which now reads 0. ~6 % of DeviceForDraw's samples in e121.
- **584 (`pgr4_ring_run_delta_lines`, e124):** a ring run's next draw had only its delta's first four lines
  prefetched; deltas average ~6 lines (the header, ~2.4 chunks, ~2.7 constant groups), written on the game thread's
  core ~0.6 frame before and out of the L2 by then: DeviceForDraw's constant group copies waited on lines 4-5 (~14 %
  of its samples). The run keeps each draw's line count (12 bytes in the run's spare room); the next draw's lines 4
  to its end (24 at most) are asked for a draw ahead, and a run's first draw gets its count for PrefetchItem's loop.
- **e124's balanced A/B (21:57-22:12, 1,200 s, 28-30 pairs each; 26.6 ms busy):** **582 -1.37 % (se 0.11 %)**,
  **583 -0.49 % (se 0.08 %)**, both kept; **584 -0.10 % (se 0.09 %)**: no gain shown, left on (prefetches only);
  **null 997 -0.04 % (se 0.10 %)**.
  Ryujinx e124v (22:16-22:23, every verify on): 3,684,471 draws checked, 0 differ; the usual 10 warnings.
- **587 (`pgr4_fast_pipeline_prefetch`, e126):** a draw whose key's inputs may have changed (another render state
  answer, primitive word, shaders or declaration: the material changes) looked its fast pipeline entry up after the
  spec section, and the entry's first load was FastDrawLocked's second hottest line in e123 (0.76 % of the render
  thread). The set (the entry's two lines, the other way's first) is asked for as soon as its index's inputs are
  known, right after the render state's answer.
- **e126's balanced A/B (22:37-22:52, 1,200 s, 28-30 pairs each):** **585 -0.19 % (se 0.08 %)**, kept; **586 +0.19 %
  (se 0.08 %)**: the inline copy made setVertexBuffers slower than the memcpy call it replaced (0.15 -> 0.36 ms a
  frame against memcpy's -0.09): taken out; **587 -0.03 % (se 0.08 %)**: no gain, taken out; **null 999 +0.05 %**.
- **The data layout lottery, seen (2026-12-09 ~23:00):** e126's run as a whole read 29.2 ms busy against e124's
  26.6 ms at the same line, with the same clocks (CPU 1020 MHz, memory 1600 MHz) and GPU time (23.8 ms): both halves
  of every target paid it. Every memory-bound function grew alike (DeviceForDraw +26 %, Give +24 %, RunRingDraws
  +24 %, FastDrawLocked +14 %), not one function's code. The sections: .data and .bss start 4 KB later in e124 than in
  e123 and 8 KB later again in e125 and e126 (the code before them grew past a page): every global's place in the
  A57's 2-way, 16 KB-a-way L1 sets moved against the heap and the stack, which did not. Pinning that phase (or the hot
  globals' placement) is a layout change, which waits for the user's word; judge single changes by in-run A/B only.
  **Clean benches back to back (23:07-23:37): e124 26.49 ms busy (9.36 us a draw), e126 29.23 ms (10.32 us), e124
  again 26.60 ms: +10.3 %**
  Where it went (samples by the sampled instruction's operand, e124 against e126 clean): FastDrawLocked's stack
  operands (spills and reloads, [sp, #..]) 1.55 -> 2.10 ms a frame, its other memory operands 5.24 -> 5.61, its
  other instructions 1.46 -> 1.91; DeviceForDraw's grown instructions are stack reloads and its prologue's store.
  Stack lines, which every call writes and reads back, losing their L1 sets to hot globals (and the code moving
  too): a fixed placement of .data/.bss (or of the render thread's stack) against the 16 KB ways would hold the
  fast case. Waiting for the user's word (a layout change).
  **Corrected (2026-12-10 00:25): it is the code's placement, not the data's.** e127 (e124 + 585, 586 and 587 taken
  out again) has e124's data exactly (g_fast_single, g_delta_device, g_draw_switches, g_capture_pool at the same
  addresses; g_ring 64 bytes on) and read **29.39 ms** clean (23:47-23:51), as slow as e126. What moved are the hot
  functions, by a few hundred bytes to 1.2 KB each (FastDrawLocked +0x4d0, WholeGeometryTry +0x400, FillTextures
  +0x4d0). Every function and every kind of instruction grew alike (~11 %). The hot path's code is far larger than the
  A57's 48 KB, 3-way L1 instruction cache (FastDrawLocked 53.6 KB, DrawStateLockedInner 56 KB, FillTextures 25.7 KB,
  WholeGeometryTry 18.6 KB), so which of its blocks evict each other moves with every placement: a lottery of about
  10 %. Holding the fast case means ordering or aligning the hot functions: the code layout the user has kept for
  later. Single changes: in-run A/B only.
- **e129's balanced A/B (00:02-00:21, 1,200 s, 38-39 pairs each):** **588 -1.20 % (se 0.08 %)**, kept; **589 -0.12 %
  (se 0.07 %)**, kept (exact); **null 998 -0.04 % (se 0.07 %)**. The run averaged 27.6 ms busy at 2,839 draws a frame.
  e131: 588's switch takes the fast path's pipeline bind too (setPipeline: 156k a 10 s in e28's op census, ~22 % of
  the draws; worth ~0.1 % at 588's ~60 ns a command, under what an A/B resolves).
  for a build whose own changes measured -0.19, +0.19 and -0.03 % in-run. .data's start mod 16 KB: e123 and e128
  0x1000, e124 and e127 0x2000 (both fast), e125 and e126 0x0000 (slow); 0x3000 not seen yet.
- **588 (`pgr4_record_ops_inline`, e128):** the recorder's per-draw commands -- the draw (drawIndexedInstanced 0.82 %
  of the render thread in e123, drawInstanced), the stream bind (setVertexBuffers 0.60 %) and the index bind -- were
  virtual calls into the proxy recorder at every draw. On the proxy and without the stage's verify (whose draws carry
  the shared words' hash first) they are emitted inline through the cursor, as the inlining pass did for the uniform
  pushes: the same commands byte for byte (the op numbers and payload sizes static_assert'ed against the recorder's).
  e128's .data sits at e123's 16 KB phase (e124 and e127 at another, e125 and e126 at the slow one).
- **589 and ConstantUpload's order (e129):** the groups model's fields every push reads (pending, literal_groups,
  model) sat after ConstantUpload's 4 KB of bytes and 2 KB of lit_owner: a line of their own a stage, apart from replay
  and literals at its head. Now first, with them, in its first line (alignas(64); member order only). And (A/B 589)
  FastDrawLocked stored 0 into g_bound.vs_constants.replay and ps_constants.replay at every draw: two lines that only
  the upload model (UploadFloatConstants, the full path without pushed constants) sets; now only after it ran
  (Bound::upload_replay_set on g_bound's first line, which SyncBound reads at every draw anyway). Both exact.
- **FastState's arrays last (e130):** its ~3.4 KB of arrays (the slots' fetch bytes and words, texture addresses,
  headers and objects, the 32 effects, the made key) moved to its end, so its scalars, most read at every draw, are
  contiguous (~600 bytes) and not three groups split by the arrays. Member order only, exact. Not measurable: it
  cannot be switched in-run, and FastDrawLocked came out 152 bytes smaller, moving every function after it (the code
  placement lottery above is larger than its likely effect). Kept on the reasoning: fewer lines a draw.
- **The switches left off before the balanced A/B, measured again (e129, each on in the toml, a null with each set):**
  first set (00:35-00:54, 1,500 s, ~24 pairs each): **520** (`pgr4_capture_give_readonly`: the render thread's
  give-back writes nothing into the capture) **-0.67 % (se 0.13 %): now on by default** (e48's +1.0 % was the old
  order's); **507** (mesh next prefetch) +3.15 %, **522** (fetch cache small only) +9.85 %: both stay off (they
  inflated that run's mean to 30.7 ms); **521** (upload clean evict) -0.02 %, **541** (chain resume) -0.10 % (se
  0.10 %): no gain, off; null 997 +0.02 %. Second set (01:09-01:21, 1,200 s, ~29 pairs): **569** +0.20 % (se
  0.08 %), **575** +0.13 % (se 0.08 %), **580** +0.53 % (se 0.09 %): all stay off; null 998 -0.05 %. (The base
  shipped 569 on with hand-off 3: told to turn it off.)
  The third set (551, 552, 584) ran with the game's default toml (the runner's put of it had failed, so the game
  wrote its own, logs off): no log; measured again on e132. lb_run2.sh now checks the toml's size after the put.
  **e132 (02:17-02:35, 1,200 s, ~28 pairs): 551 +0.33 % (se 0.08 %), 552 +0.02 % (se 0.07 %): both stay off; 584
  +0.01 % (se 0.08 %)**, no gain a second time (e124: -0.10 %): off by default from the next build; null 997 0.00 %.
- **Ryujinx (every verify on): e129v 3,764,763 draws checked, 0 differ; e132v (582-585, 588 with the pipeline
  bind, 589, ConstantUpload's and FastState's orders, 520 on) 3,936,713 checked, 0 differ;** the usual 9-10
  warnings.
### The hot code pinned (2026-12-10, the user's go-ahead: `PGR4_PIN_HOT_CODE`, tools/switch/pgr4_switch.ld)

- **Why:** the placement lottery above (~10 % between builds of the same renderer). The render thread's per-draw path
  is ~190 KB of code (FastDrawLocked 53.6 KB, DrawStateLockedInner 56 KB, FillTextures 25.7 KB, WholeGeometryTry
  18.6 KB, ~40 smaller functions) against the A57's 48 KB, 3-way L1 instruction cache (16 KB ways, 64-byte lines,
  256 sets): which hot lines share a set moved with every function the linker put before them.
- **How:** libnx's switch.ld copied as tools/switch/pgr4_switch.ld, with a block right after crt0: each of six big
  functions at `ALIGN(16 KB) + its phase`, the ~42 others (and memcpy, memset, memcmp from newlib's libg.a) packed in
  call order, a 64-byte line each, from `ALIGN(16 KB) + the pack's phase`. The patterns are the mangled names'
  prefixes with `.text.` and `.text.hot.` (PGO's hot part; LTO's `.lto_priv` copies match the trailing wildcard;
  never `.text.unlikely.`, PGO's cold part). app/CMakeLists.txt's `PGR4_PIN_HOT_CODE` (on) swaps the build's
  switch.specs to it at configure and relinks when it changes. Nothing else moves them now: code added anywhere
  else leaves every phase as it is; a pinned function's own growth moves only what follows it in the pack.
- **The phases** (the session's pin_plan.py over e132's line-bench samples, 19,632 render-thread samples): each
  function's sampled 64-byte lines, placed at a phase, land in set (phase/64 + line) % 256; the cost is the samples
  of the lines past the three heaviest in each set. e132 as built: 2,550; packed in plain call order: 2,056; the
  plan (random-restart local search): 1,622. FastDrawLocked 0x2880, WholeGeometryTry 0x1740, FillTextures 0x0040,
  DeviceForDraw 0x1900, PushFloatConstantsGroups 0x2e00, DrawStateLockedInner 0x2000, the pack 0x25c0.
- **e133 (e132's code, pinned): clean 25.69 ms busy at 2,833 draws a frame, 9.07 us a draw, against e132's
  27.66 ms (9.76 us) in the same session (06:11 and 06:32), and 25.63 ms (9.05 us) again at 07:03: -7.2 % for the
  same code.**
- **e133n (the same code pinned in plain call order from a 16 KB boundary, the model's 2,056): 27.30 ms (9.63 us,
  06:49):** pinning alone is not the gain, the placement is: the model's order (e132 2,550, e133n 2,056, e133 1,622)
  is the console's (27.66, 27.30, 25.69 ms).
- **tools/switch/pin_plan.py:** the planner as a tool of the repository (the render thread's samples from the
  profiler's rex_profile.log, its busy reports; `--write` writes pgr4_switch.ld from libnx's switch.ld). Many
  placements score about the same: plan again only after the hot functions changed much, and measure the plan
  against the one in use (clean benches, the same session).
- **The planner pooled (07:20-07:40):** `--elf`/`--profile` pairs pool the samples of builds of the same code by their
  place in each function (counted from the function's own start, as the pinned layout starts every function at a
  line; the first plan rounded the starts of the unpinned e132 down to a line). Five runs of e132's code (e132 x2,
  e133 x2, e133n): e133's plan scores 6,668, plain call order 7,430, a new search 5,810 (FastDrawLocked 0x0c00,
  WholeGeometryTry 0x3e00, FillTextures 0x3b00, DeviceForDraw 0x0080, PushFloatConstantsGroups 0x2580,
  DrawStateLockedInner 0x24c0, the pack 0x11c0): e136 (e135's code with it) against e135, clean.
- **e134's Ryujinx run (07:23-07:29) reached only the intro films (96 draws checked):** the PC was busy with a
  build and three planner runs, and the guest kept being suspended (the clock notes); no error. Verify again on
  a quiet PC.
- **The comparison (clean benches, 07:51-08:46; draws a frame ~2,830 but where noted):** e133 (e132's code, the first
  plan) 25.61 ms (a third time: 25.69, 25.63, 25.61); e135 (the same code and placement, 584 off) 25.73 (its first run,
  26.50 at 2,864 draws a frame, stood elsewhere on the line); **e136 (e135's code, the pooled plan) 25.38 ms, 8.97 us a
  draw**: the pooled plan -1.4 % against the first, **-8.2 % against e132 unpinned (27.66)**; e134 (e135 with
  HostSurface's per-draw fields packed into its first line, the struct 64-byte aligned) 26.14 and 26.26: **+2 %, taken
  out** (not switchable; why is open: the aligned allocation moved the surfaces, or the packed line is read where it
  was not before). 584 off is level with on (e133 against e135: the A/B's answer).
- **Ryujinx e136v (08:50, a quiet PC, every verify on): 3,644,211 draws checked, 0 differ;** the usual warnings.
  pgr4_switch.ld holds the pooled plan (FastDrawLocked 0x0c00, WholeGeometryTry 0x3e00, FillTextures 0x3b00,
  DeviceForDraw 0x0080, PushFloatConstantsGroups 0x2580, DrawStateLockedInner 0x24c0, the pack 0x11c0).
- **590 (`pgr4_zero_stream_once`, e137):** BindWholeStreams and BindStreams bound the zero stream (the missing vertex
  inputs' defaults at kZeroStreamSlot) at every draw: its view built and SetVertexBuffer's five compares against
  g_bound.streams[kZeroStreamSlot], a line of its own (~28 % of BindWholeStreams' samples in e123). Only those two
  binds use the slot, both with the same view (g_bound.zero_stream, made once a command list): Bound::zero_bound, on
  g_bound's first line and cleared with the list by ResetBound, skips it after the first. Exact. **Balanced A/B on
  e137 (09:18-09:32, 900 s, 43 pairs): -1.40 % (se 0.09 %)**; null 999 -0.03 %. The run averaged 25.61 ms.
- **The pin's layout 12 (tools/switch/pin_plan.py `--layout 12`):** the four big functions of the pack (BindStreams,
  PrepareGeometry, UploadVertexFetchData, PushFloatConstants) at phases of their own, the rest split into a dense
  pack (the hot small ones) and a sparse one. On eight pooled runs of e132's code: layout 7's best 8,072 (the
  committed plan: 150 restarts find no better), layout 12's 7,548 (seed 2). e138 = e137's code in layout 12,
  against e137, clean.
- **e137 against e138 (clean, 09:45-10:11): e137 (layout 7) 25.53 ms; e138 (layout 12) 24.87 ms (8.78 us a draw),
  -2.6 %, the first clean run under 25 ms.** e137 read above e136 (25.38) although 590 is -1.4 % in its own A/B: 590
  made BindWholeStreams and BindStreams, members of layout 7's pack, a little larger, and every member after them in
  the pack moved (the pack's tail back in the lottery). Hence the packs' fixed slots: pin_plan.py now puts each pack
  member at its own offset from the pack's start with room to grow (its size and a seventh, at least 256 bytes), from
  the build to be linked (`--target-elf`); a member that outgrows its room fails the link (plan again). e139: e137's
  code in layout 12 with slots (a plan of ten pooled runs).
- **Lost runs (10:22-10:40):** e137's second run ended in a career menu (the navigation misread: 2,782 draws a frame,
  22.55 ms, void); the next one's NRO swap failed on an FTP 451 after setting e137 aside (the card without its NRO for
  a while: e138 put in place by hand). lb_run2.sh now tries each rename four times.
- **The bench's own costs:** the bench toml times the GPU (renut_gpu_profile = 10, masseffect_gpu_marks_categories):
  timed frames work out per-draw labels and marks; with the counts of the 10 s lines (Latch().counts, logs on), a
  release build (logs off) pays neither. Equal in both A/B halves.
- **The layouts, clean (10:37-11:25): e138 (layout 12) 24.61 and 24.95 ms more (mean of three 24.81); e137 (layout 7)
  25.67 (mean of two 25.60); e139 (layout 12 with the slots) 24.88.** Layout 12 -3.1 %; the slots cost nothing and keep
  the packs' members still when code grows: **pgr4_switch.ld is now e139's plan** (FastDrawLocked 0x0400,
  WholeGeometryTry 0x3640, FillTextures 0x3540, DeviceForDraw 0x18c0, PushFloatConstantsGroups 0x1fc0,
  DrawStateLockedInner 0x1d40, BindStreams 0x3a00, PrepareGeometry 0x0440, UploadVertexFetchData 0x1040,
  PushFloatConstants 0x2180, the dense pack 0x34c0, the sparse pack 0x1a00). **Ryujinx e137v (590): 3,317,278 draws
  checked, 0 differ;** the usual warnings.
- **e138's profile (three runs pooled):** FastDrawLocked 31 %, WholeGeometryTry 8.6 % (MeshObjectHit 3.2 % of it, its
  entry's first load 1.2 %: the prefetch is issued a few instructions before), DeviceForDraw 6.8 %,
  PushFloatConstantsGroups 4.4 %, FillTextures 4.3 %, memcpy 4.2 %, PagesCleanImpl 2.6 % (CardGroupsClean's group
  loads 1.5 %). 64 % of the mesh objects' hits prove their copies again (429,348 of 666,658 in 10 s): the interval
  ends at each kick (FinishRecordingLocked, ~52 a frame).
- **591 (`pgr4_mesh_probe_ahead`, e140):** a mesh object hit's first load of its entry (MeshObjectHit's key compare,
  draw.cpp's `p.entry->hash`) was the largest single line of WholeGeometryTry (1.2 % of the render thread in e138's
  three runs): MeshProbeMake asks for the entry's lines a few instructions before the compare. The entry's index is
  the key's hash before the index buffer's words go in: the draw's device words (each used stream's fetch words, its
  source and stride), its call (base, count, start index, indexed) and the shaders' and declaration's records. Right
  after DeviceForDraw applies the draw's delta (RunCaptureItem), PrefetchMeshAhead makes that hash with the last fast
  draw's vertex shader and declaration (~82 % of the race's draws keep their pipeline: 154,663 pipeline lookups for
  846,283 fast draws in 10 s) and asks for the entry's lines (MeshProbeMake's own set), about the fast path's checks
  (~3 % of the thread, ~270 ns a draw) before the compare. Prefetches only; a wrong guess fetches lines no one reads.
  Not tried first: the hint by sequence (507, the last frame's order) re-measured +3.15 %.
  **Balanced A/B on e140 (11:56-12:05, 900 s, 43 pairs at 2,865 draws): +4.12 % (+1.04 ms, se 0.019 ms)**; null 999
  +0.00 %. ~360 ns a draw, far more than its own work: the call out of the pinned block (instruction-cache misses on
  the pinned code's sets) and six lines a draw asked for, the guesses' among them. Taken out (not kept off): a third
  mesh look-ahead that loses (507 +3.15 %, 569 +0.11 %).
- **Looked at, not changed:** the re-proofs are about one per distinct mesh a frame (1,431 a frame of 2,222 hits),
  so fewer intervals would save little; CardGroupsClean's group loads come to ~25 ns each (L2 hits, 4 views a part).
  PushFloatConstantsGroups' hot lines are its entry and the summary's first line (`summary.used`, `groups`), not the
  literal runs.
- **592 (`pgr4_capture_give_batch_128`, e141/e142):** the render thread gave its drawn captures back to the pool 32
  at a time; the pool's lock (its line last the game thread's, which takes captures under it) was CapturePool::Give's
  hottest line (~0.5 % of the thread, ~88 locks a frame). Now 128 at a time (a quarter of the trips; the game
  thread's takes stay 32). **Balanced A/B on e141 (12:33-12:47, 900 s, 42 pairs, 591 off by its toml): -0.26 %
  (se 0.08 %)**; null 999 +0.16 %. Small; kept. Ryujinx e142v (592): 4,041,551 draws checked, 0 differ; the usual warnings.
- **e140 clean (591 on): 26.06 ms** (e139 24.88): 591's cost again.
- **Pin layout 13 (pin_plan.py `--layout 13`):** layout 12 and the per-draw functions e139's profile still found
  outside the block (~2 %: FastDrawLocked's and SetSampleMaskLocked's lambdas, CheckBoundFetchEndians,
  PendingExportSlotsMemo, UploadRing::Allocate and the StreamKey map's find in the dense pack, ExpandElement<2> in the
  sparse one). pin_plan.py now reads weak symbols (template instances) and sizes a member's slot by every section its
  pattern takes (a prefix can take a function's clones). e143 = e142's code in layout 13 (ten pooled runs): **clean
  25.58 and 25.37 ms against e142's 25.11 (same 2,833-draw scene): +1.5 %, not taken.** e142's second run stood at
  the 2,864-draw scene (25.83 ms, 9.02 us a draw): the start line has two scenes; compare runs of one scene only.
- **Where the render thread's memcpy goes (the profiler's lrleaf lines, e121's line):** FlushVertexFillsLocked's fetch
  data copies at the kick ~38 % (~1.1 MB a frame of buffers the game rewrites each frame: the copy is the snapshot,
  kept), ResetBound ~17 %, the recorder's setVertexBuffers ~13 %, the rest scattered.
- **585 (`pgr4_reset_bound_in_place`, e125):** ResetBound (each command list's first draw, ~3 a frame) assigned
  `g_bound = Bound{}`: a 25 KB temporary value-initialised on the stack and copied over. Now value-initialised in
  place: the same state, no copy.
- **586 (`pgr4_record_small_arrays_inline`, e125):** the recorder's PutArray called memcpy for a few dozen bytes (the
  stream views and slots at each stream bind): up to 256 bytes are copied inline.

### Not done: the GOT (2026-12-09)

e84's and e86's profiles, each render-thread sample charged to the global its load (or one of the two before it)
reads: ~10 % of the thread's samples sit at loads through the GOT (the extern globals of other files: the switch
table, Latch(), the epochs of surfaces.cpp and textures.cpp, ...), 4.9 % in FastDrawLocked alone; part of that is the
data load behind each, so hidden visibility (direct addressing) might save ~3-5 %. It is a compiler/visibility change
of LTO's kind: asked, the user (~10:20): "Dont do pgo+lto unless I expressly say so". Not done; nor grouping the hot
epochs into one block (layout, and no in-run A/B could measure it).
(2026-12-10, tested on a two-file program with this toolchain's flags: `-fvisibility=hidden` alone changes nothing for
an extern declaration; `#pragma GCC visibility push(hidden)` forced into every file removes the GOT load, and LTO
removes it as well; ld.bfd does not relax the GOT loads. e142: FastDrawLocked 191 GOT loads, FillTextures 303.)

### The game thread's host code (2026-12-10 evening; the user: cut it to 33-50 % of what it is)

- **Where it stood (e142/e143 clean runs, the line's last 250 s, four runs pooled):** the game threads' running
  samples 79.9 % guest code, 20.1 % host; the Main XThread (47 % of them) 38.7 % host, the other game threads 0.5-4.5 %.
  The main thread's host time: the capture's delta (Lines64DifferMask 7.0 %, CaptureDelta 4.8 %, PrefetchDeltaLines
  1.1 %), the native setters 9.1 % and their hook wrappers 2.0 % (SetTexture 2.3, SetStreamSource 2.0, ...), QueueDraw
  5.4 %, the ring push 3.2 %, CapturePool 1.1 %, the rest 5.3 %. The bench runs at the game's own 30 fps (frame_cap
  "Game": both A/B halves 30.00 fps); the profiler header's "game 33.8 fps" counts something else.
- **Why the delta was so dear:** ssasr's marked deltas (ssasr_renut_host50 #2: only the chunks the setters marked and
  the dirty tags name are compared) were off: at the first frame PGR4 changes device chunk +0x2F80 (+12191, the device's
  own vertex declaration: A/B 543's boot finding) with no mark, the first sparse check (every 256 deltas) saw it, and
  that turns the marked compare off for the whole run. Every delta then compared all 40 read chunks with the shadow and
  copied every dirty constant group (1,821 bytes a draw: 4.3 chunks, 12.7 groups). A console run with
  ssasr_renut_host50_verify (every delta checked whole; title, menus and the attract race, 518,953 draws): that one
  change, once, and no other; the marked deltas then kept 262 bytes a draw (2.0 chunks, 1.5 groups: #5 leaves out the
  groups the game wrote unchanged).
- **593 (`pgr4_marks_learn`, e144):** that chunk compared at every marked delta (one line), and a chunk a later sparse
  check finds changed with no mark joins it (logged) instead of turning the marks off (past 8 learned chunks they go
  off as before). DeltaChain::marked: the chain's path decided at its rebase (every frame's first draw), as a chain
  begun with every chunk compared keeps no shadow of the constant groups. **Ryujinx e144v (every verify on): 4,002,392
  draws checked, 0 differ**, 279 bytes a draw, no chunk changed unmarked. **Balanced A/B on e144 (16:08-16:22, 900 s,
  43 pairs): render thread -1.79 % (-0.44 ms, se 0.022 ms; the smaller deltas); all threads' CPU -2.47 ms a frame (se
  0.06), -2.06 ms (se 0.04) of it off the render thread: the game thread's;** null 999 +0.01 ms.
- **DrawCapture::narrow beside vertices/indices (e144):** CapturePool::Measure (each queued draw's held bytes) read it
  on a line nothing else touches (offset 472): QueueDraw's most sampled instruction, 1.4 % of the main thread. Member
  order only; not switchable.
- **The A/B's game-thread figure:** each half now has "main thread X ms a frame" (the Swap thread's CPU ticks; e144's
  first form looked the thread up by name and found none).
- **e144 clean (16:32-16:36), the main thread by function:** host 34.6 % (was 38.7 %); CaptureDelta 9.6 % (MarkedDelta
  inline in it): its most sampled line N16's write prefetch of the delta buffer (2.2 % of the thread: 8 lines asked for
  at once for a ~280-byte delta), MarksLearnOn()'s static guard 0.45 %, the compares 1.2 %; QueueDraw 3.0 % (5.4 %
  before the narrow move: Measure no longer misses); the native setters 10.3 % and their hook wrappers 2.4 %, mostly
  the guest headers' misses (SetTexture's texture header, SetStreamSource's buffer header).
- **594 (`pgr4_delta_out_prefetch_off`, e145):** N16's prefetch left out. The learned chunks, the learn switch and the
  path (593) are now read from the chain's first line (DeltaChain::learned, learn, marked, out_prefetch; set at each
  rebase), not through MarksLearnOn()'s guard.
- **Balanced A/B on e145 (17:09-17:19, 1,200 s, 37-39 pairs each), with the main thread's figure:** **593: main thread
  -2.36 ms (se 0.012) = -8.4 % of 28.1 ms; render thread -0.51 ms (se 0.029) = -2.1 %.** **594: main thread -0.48 ms
  (se 0.013) = -1.8 %; render thread median -0.07 ms** (its mean is spoiled by one pair with a 140 ms hitch in its off
  half; trimmed mean -0.10 ms). Null 999: main thread +0.002 ms (se 0.008), render thread -0.007 ms. Both kept. The
  run's halves: main thread ~25.5 ms a frame, render thread ~23.2 ms, both under the game's 33.3 ms at 30 fps.
- **e145 clean (17:30-17:34): render thread 23.05 ms busy at 2,836 draws a frame, 8.13 us a draw** (e142 25.11): the
  smaller deltas. The main thread's host time 33.5 %: native setters 10.6 %, CaptureDelta 8.0 % (the compares and
  copies themselves), the ring push 3.6 %, QueueDraw 3.0 %, hook wrappers 1.9 %, CapturePool 1.2 %, the rest a
  scatter of 0.1-0.3 % items (memcpy 0.3 %, the kernel's object table 0.2 %, ...).
- **e146: the acquire loads at every draw made plain** (each held every later load back while its line missed):
  QueueDraw's backlog cap (a static's guard: a plain global now), CaptureDelta's layout guard set-up (a static's guard:
  DeltaChain::guard_ready), the binding generation (relaxed, the acquire fence only before a lookup), the twin flag
  (relaxed: a set flag goes on to the twin mutex, which orders what follows). Exact; not switchable. The null target's
  halves read the main thread at 25.25 ms a frame in e146 against 25.77 in e145 (two builds: the placement differs too).
- **595 (`pgr4_stream_prev_prefetch`, e146):** SetStreamSource asks for the previous buffer's header line (its fence
  words) before it reads the new buffer's header, so the two misses overlap. **Balanced A/B (17:45-17:59, 900 s, 43
  pairs): main thread -0.027 ms (se 0.011), render thread +0.009 ms (se 0.021); null -0.009 ms (se 0.006).** Small; kept
  (a hint only).
- **e147:** QueueDraw skips the PrefetchDeltaLines call when the chain is marked (it only returned: 0.6 % of the main
  thread); CaptureDelta's verify test from DeltaChain::verify (set at the rebase), not the render thread's switch
  table through the GOT (0.3 %); RingRunLimit and RingDrawRunsOn (every push) as plain flags, not statics' guards.
  **Ryujinx e146's and e147's changes, e147v (every verify on): 3,710,275 draws checked, 0 differ.**
- **e147 clean (18:18-18:22): the main thread's host share 32.2 %** (e142 38.7 %); render thread 23.35 ms.
- **The census (e147's code, BANJO_SWITCH_DIAG_CENSUS_RENDERER, new: the censuses in banjo_renut_gpu only; the whole
  BANJO_SWITCH_DIAG_CENSUS compiles the renut target's four hot shards again at ~9 GB each and ran the PC out of
  memory), the line, a second:** 86,042 deltas: 2.50 chunks marked, 3.50 compared, 2.37 taken; 2.7 % of the marked
  deltas carried a state tag (so ssasr's narrowed tags, N18, have nothing to narrow here); 2.70 constant groups dirty,
  31.4 % the same as the shadow; 300 bytes a delta. Setters 416,000 calls (~4.8 a draw): SetTexture 104,500 (206 ns,
  43.9 % changing nothing), sampler states 150,000 (80 ns, 79.2 % nothing), render states 64,000 (167 ns), streams
  98,000 (193 ns, 26.3 % nothing); draws 1,458 ns each, CaptureDelta 946 of them (the census's own timers included).
  The setters' time is mostly the guest headers' misses (a texture's or buffer's header line, read to build its
  fetch words): no host-side cache of them is exact without knowing the game left the header alone (the store cards
  cover only the GPU's views, and Renut clears them as it reads).
- **596 (`pgr4_marks_blind_take`, ssasr's #45) and 597 (`pgr4_groups_uncompared`, #5 off), e148, decided at each
  rebase.** A compare is ~42 ns (both lines out of the L1 after the game's ~5.5 us between draws). **Balanced A/B
  (20:51-21:10, 1,200 s, 37-39 pairs): 596: main thread -0.177 ms (se 0.009), render thread +0.046 ms (se 0.024):
  kept on. 597: main thread -0.319 ms (se 0.007), render thread +0.269 ms (se 0.021, +1.1 %: it applies the groups the
  compare left out): off by default.** Null: main thread -0.000 ms, render thread +0.014 ms.
- **e149:** the draw hooks' Active() reads the shutdown flag relaxed (was acquire, at every draw); IsRecordingCommandBuffer
  inline in command_buffers.h (a call into command_buffers.cpp at every draw hook); CaptureDelta calls
  SasrtNoteKickStreams only when the key is on (DeltaChain::kick_notes; a rebase calls it either way). Exact.
- **e149 clean (21:25-21:29): the main thread's host share 31.3 %**, render thread 23.25 ms.
- **598 (`pgr4_header_prefetch_ahead`, e150):** the setters' guest header misses (SetTexture 206 ns, SetStreamSource
  193 ns a call in the census, one memory miss each) predicted from the last frame: each SetTexture, SetStreamSource
  and SetIndices on the drawing device notes the header line it reads (HeaderSeq: this frame's list and the last
  one's, turned over at the Swap), finds itself in the last frame's list (a few entries either way when the sequence
  drifts) and asks for the next entry's header. **Balanced A/B (21:49-21:59, 900 s, 43 pairs): main thread -0.347 ms
  (se 0.008) = -1.35 %; render thread +0.013 ms (se 0.018);** null +0.001 ms. Kept: a change that helps any game whose
  frames repeat their draws. e153: the two lists' lines asked for 16 entries ahead (SetTexture had waited on them).
- **600 (the next call's previous resource's header too) and 601 (`pgr4_next_delta_prefetch`: the next draw's delta
  buffer asked for for writing at a draw's end), e152:** main thread +0.016 ms (se 0.009) and +0.001 ms (se 0.008): no
  gain; 600 taken out, 601 off by default. SetShaderConstantsB sets each word once (its bits gathered), not each bool.
- **Core 3 (the user: its host code down 30 %; the stage 14.1 %, the XMA Decoder 13.5 %, the Audio Workers 2.1 % of
  the core on the line, e149).** The A/B halves report the stage thread's ms a frame (its kernel handle kept, its
  ticks read at the half switch).
  - The stage: Play read OpCensusOn()'s static guard at every command (6 % of the stage thread, the census off): read
    once a chunk now. **599 (`pgr4_stage_peek_lead`, e151): the stream line 384 bytes past the peek cursor asked for as
    it moves on (its header loads were 14 % of the stage): stage thread -0.478 ms (se 0.004) = -11.4 %** (43 pairs,
    22:12-22:26); main and render threads unchanged.
  - The XMA Decoder (PGR4's sounds are Opus, XMO): DecodeXmoFrame's samples vector moved every kept sample to the
    front at every frame and took each packet through a packet buffer (the thread's memcpy, 7.8 %): a buffer with a
    read position (PcmBuffer), packets decoded in place; the frame's planes not zeroed whole. **`pgr4_xmo_pcm_store`:
    a sound's Opus decoded once and kept.** First form (e151), keyed by the sound and served to contexts put at packet
    0: 30 % of the packets (the loops go back to a loop start inside the sound, where a context's decoder is put
    kXmoPreroll packets earlier). Second form (e152): chains keyed by the packet the decoder was put at (a context put at
    packet q makes exactly the chain a fresh decoder makes from q), readers counted, the least recently read unread
    chains evicted under pgr4_xmo_pcm_store_mb (48), a chain over 4 MB (music) decoded as before. **e152 on the line:
    759,176 packets read from the chains, 15,229 decoded into them, 3,411 by contexts (99.5 % kept); the XMA Decoder
    13.4 % -> 6.4 % of core 3.**
  - **Core 3's host threads, e152: stage 12.6 %, XMA 6.4 %, Audio Workers 2.1 %: 21.2 % (e149 29.6 %, -28 %).**
  - **602 (`pgr4_stage_mark_prefetch`, e153): bindTextures asks for each newly bound texture's object (its epochs) as
    soon as its handle is known (markSampled loaded them cold, one after another: 6 % of the stage); the epochs written
    only when they change. 603 (`pgr4_stage_peek_lead_far`): a second stream line, 768 bytes past the peek cursor.
    Balanced A/B (23:35-23:54, 1,200 s, 39-40 pairs): 602 stage thread -0.026 ms (se 0.003) = -0.7 %; 603 -0.087 ms (se
    0.002) = -2.3 %;** null +0.003 ms; main and render threads unchanged. Both kept.
  - **The XMO store's verify on the console (pgr4_xmo_pcm_store_verify, the line, 00:03-00:06): 321,216 packets checked
    against the context's own decoder, 0 differ.**
  - **Core 3's host threads, e153 (the A/B run): stage 12.1 %, XMA 6.4 %, Audio Workers 2.1 %: 20.6 % of the core
    (e149 29.6 %): -30.4 %, the user's goal.**
- **Ryujinx e153v (every verify on): 4,195,445 draws checked, 0 differ** (e149-e153's changes; the XMO store's own
  verify reports every 16,384 frames, which this run's intro and menus did not reach: checked on the console).
- **The main thread on e153 (the A/B run's null halves, 2,837 draws): 25.7 ms a frame against ~28.6 at the start
  (e142-e143): the host code ~11.2 -> ~8.3 ms a frame (-26 %), 32.1 % of the thread.** What is left is mostly the
  guest headers' misses in the setters (~2.5 ms) and each draw's capture and hand-over (~3.9 ms: the delta, the queue,
  the push: its stores and their release to the render thread's core).
- **ssasr_submit_worker on core 3 (e153, toml only, a null-only A/B run each way, 00:15-00:35): main thread 30.9 ms a
  frame with it against 25.7 without, GPU 28.4 against 23.9 (its run stood at the 2,864-draw scene, the other at
  2,833): far worse; stays off.**
- **e154 (2026-12-11): 604-606.** Ryujinx e154v (every verify on): 3,891,846 draws checked, 0 differ.
  - **604/605 (`pgr4_capture_reuse_older`): the chain's batch of captures taken 512 (605: against 128) before the free
    list's end** (the newest given back were the most recently read on the render thread's core). Balanced A/B
    (05:58-06:13, 1,200 s, 28-29 pairs): 512 against the end, **main thread +0.328 ms (se 0.012), render thread +0.129
    ms**; 512 against 128, main +0.181 ms. The older, the slower: the newest captures are still in the shared L2, the
    older ones in memory. Off (0) by default.
  - **606 (`pgr4_draw_hot_line`): the switches every draw read (ssasr_host50's #2, #15 and H9 and their latch,
    HookFastPathsOn's flag, DeltaPrefetchOn's latch and A/B word, the marks' failure flags, the mark check's period and
    count, the binding generation and H9's kept answer) on one line (DrawHot), set at each frame's Swap; the marks'
    failure flags clear its copy where they are set; the binding generation raised beside g_last_binding_gen. Main
    thread -0.478 ms (se 0.010) = -1.81 %, render thread -0.071 ms (se 0.026);** null +0.004 ms. Kept: each of those
    loads was a line of its own, mostly out of the A57's two-way L1 by the next draw.
- **e155: 607-609.** 607 (`pgr4_set_texture_batch`) SetTexture's six fetch words worked out first and written as one
  compared group (their lines marked once); 608 (`pgr4_setter_shadow_prefetch_off`) no chain shadow line asked for at
  each setter write (H31); 609 (`pgr4_stack_headers_fast`) the stack header test with its switches from DrawHot. The
  setters' A/B words (595, 598) and H72's item set once a frame (HeaderSeq's first line). Ryujinx e155v: 4,317,580
  draws, 0 differ. **Balanced A/B (07:26-07:45, 1,200 s, 28-30 pairs), main thread: 607 -0.066 ms (se 0.008), 608
  -0.044 ms (se 0.011), 609 -0.141 ms (se 0.010);** null -0.007 ms; render thread unchanged for all three. All kept.
  The main thread's host share on the line: 30.2 % (e153 32.1 %).
- **e157-e159: 610-612.** 610 (`pgr4_setter_hot_line`): copies of the setters' globals
  (compare-on-set, tags apart and the chain's tags slot, the chain's prefetch slot and shadow, the setter log's slot)
  and the render and sampler state hooks' items (#11, #10) on one line (SetterHot), the copies written at every write
  of their globals (SyncSetterHot), each read through SetterField (the address chosen by the A/B half, then one load:
  an empty asm keeps the compiler from loading both). 611 (`pgr4_push_hot_line`): the plain push's switches (#1,
  LockfreeOn, RingDrawRunsOn, RingRunLimit) on one line once a frame, and the tile twin hook (FlushHeldTwin, set in
  PGR4) called only while a draw is held (its armed flag, g_twin_holding): unarmed it returned at its first test, after
  a t_render_thread read (a call) and an indirect call at every push. 612 (`pgr4_setter_device_cached`): DeviceAt
  takes the drawing device's touch slot and bytes from SetterHot (set at PlaceDeltaShadow, cleared by
  TrackDeviceTouches at that address), not the touch map's and the guest base's lines. Ryujinx e157v 4,286,870 and
  e159v 4,018,249 draws, 0 differ. **Balanced A/B on e159 (08:11-08:30, 1,200 s, 28-30 pairs), main thread: 610
  -0.145 ms (se 0.011), 611 -0.197 ms (se 0.021), 612 +0.014 ms (se 0.009);** null -0.014 ms; the render thread
  unchanged. 610 and 611 kept; 612 off by default (no gain).
- **The main thread's pin, tried and dropped (the user: "you can try pinning the main thread", then "just get rid of
  the pin for main thread only makes sense for render thread").** A second block after the render thread's in
  pgr4_switch.ld held the main thread's hottest host functions (CaptureDelta, SetTexture, QueueDraw, SetStreamSource,
  SetPredication, SsFilter in 16 KB slots of their own, ~80 smaller setters, hooks and helpers in one pack; 320 KB),
  planned by a model like pin_plan.py's that also scored the game's code where the build put it (the main thread's
  core runs it too: 90 % of its game-code samples in 152 KB of lines, three times the L1 instruction cache, spread
  evenly over the sets). The model's gain was small (e155 3,613, the plan 3,470), and e159 with the block read 26.01
  ms a frame on the main thread against e155's 25.70 in its A/B's null halves, although 610 and 611 took 0.34 ms off
  it, which first read as the block costing the main thread ~0.6 ms. Taken out (the user's word). **That reading was
  wrong:** e160 (e159's code without the block, 612 off) read **27.18 ms** on the main thread (a null-only run,
  08:52-08:58; the render thread level at 24.46 ms busy). The same code with the block was 1.2 ms faster; e155's
  unpinned layout 0.3 ms faster still. **The main thread's time moves by more than 1 ms with where the game's code
  lands in a build** (its core runs that code, 152 KB of hot lines in a 48 KB instruction cache): a run of one build
  repeats within ~0.05 ms (e153: 25.74 and 25.74), builds do not. Cross-build figures for the main thread carry that
  lottery; only the in-run A/Bs separate a change from it. The base's batch 1 brings a hot-function layout tool
  (tools/hot_layout.py, idea 67), and PGO+LTO places the code again anyway.
- **The line bench's launch:** the HOME menu's tile order follows the last played game, and other sessions' runs leave
  the cursor anywhere; twice a run opened something else (the title check skipped it). lb_run2.sh now puts the cursor
  on PGR4's tile from screenshots first (home_pgr4.py: the cursor's cyan border, PGR4's tile by its colour).
- **Looked at, not changed:** the ring push's compare-and-swap at every draw (0.8 % of the main thread) is a release
  that waits for the draw's stores; runs average 10.5 draws and the render thread closes only 934 of 80,870 runs (10 s),
  so the line is not contended, and publishing less often would move the same wait to the chain lock's release. The
  submit worker (ssasr_submit_worker) stages every dirty constant group raw (12.7 a draw) for the worker to compare:
  more stores on the game thread than the marked delta's compare-then-copy (1.7 groups).
