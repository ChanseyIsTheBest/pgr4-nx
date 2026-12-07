# Removing emulation from the render thread: how much, and a plan (pgr4-nx, 2026-12-07)

The user, 2026-12-07: "How much emulation is removable from the render thread think big and come up with a plan
document". This is that plan. Every figure comes from the user's St Petersburg race on the PGO+LTO build (2026-12-06
14:33-14:36, out/console_logs/2026-12-06_user_run) unless it says otherwise; estimates are marked as such.

## The answer in short

- **Today** the render thread spends **9.65 us a draw**, ~4,000 draws a frame in St Petersburg: **38.5 ms a frame**, the
  frame-rate limit (19.5 fps; GPU 31.8 ms). About **70 % of it is emulation** of the 360's GPU and D3D, 12 % hands the
  game thread's draws across, 9 % is what a native renderer does too, 10 % is unattributed (mostly copies).
- **Removable, estimated: 55-70 % of the render thread** (5.2-6.7 us of the 9.65 us a draw), nearly all of it emulation.
  The end state is **about 3.0-4.5 us a draw: 12-18 ms a frame** in that race. The render thread would stop being the
  limit; the GPU (31.8 ms there) and the game threads would be.
- **The floor** is what a native renderer pays (~0.9 us a draw today: binding and the draw call) plus a minimum hand-over
  (~0.5 us) plus the work real changes need (new draws, dynamic geometry): about 2 us a draw, ~8 ms a frame.
- **Three big ideas carry most of it,** none adding work to the game threads (the user's rule) and all exact:
  1. **Translate each draw once, then replay it** ("draw packets", recorded deko3d command lists called with
     `dkCmdBufCallList`). The draw stream barely changes from frame to frame: 89.6 % of texture slots answered by the
     slot's last value, 100 % of render states found by content, 99.8 % pipeline cache hits.
  2. **Let the MMU say what the game wrote** instead of store cards: read-only pages and one fault per page the game
     writes. It replaces the per-draw proofs on the render thread and could take the card marks off every guest store on
     the game threads (14.0 G card marks in PGR4's census run).
  3. **Let the GPU read the 360's own layouts:** the float constants where the game thread's capture already put them,
     and dynamic vertex data as raw big-endian bytes swapped and unpacked in the vertex shader.

## Where the render thread's time goes

The race's render-thread samples (2,183 over 9 reports, scratch rt_areas.py), each function put in one area by its name;
FastDrawLocked's own lines (22 % of the thread) split by its stages as measured line by line on batch 5 (pipeline key
24 % of it, textures 19 %, native binding and draw 19 %, vertex fetch 9 %, render state 6 %, unknown lines 18 % spread
pro rata):

| Area | Share | us a draw | ms a frame | Mostly |
|---|---|---|---|---|
| Geometry: vertex and index data | 29.7 % | 2.86 | 11.4 | WholeGeometryTry 5.9 %, PagesClean 4.1 %, ConvertVertices 3.5 %, MeshObjectHit 3.3 %, BindStreams, RangeEntry, PrepareGeometry, vfetch in FastDrawLocked |
| Pipeline and render state | 13.1 % | 1.26 | 5.0 | the pipeline key from 360 state (FastDrawLocked), RenderStateIdLocked, ComputeViewport, shader specialisation words |
| Textures: fetch constants to host textures | 12.2 % | 1.18 | 4.7 | FillTextures 5.5 %, the fetch words in FastDrawLocked, ReadLevel, BindTextureLocked |
| Capture replay (the hand-over) | 11.5 % | 1.11 | 4.4 | the render loop 4.6 %, RunCaptureItem 2.8 %, DeviceForDraw 2.2 %, locks |
| Unattributed (mostly copies) | 9.7 % | 0.94 | 3.7 | samples without a symbol, malloc/free |
| Native: binding and the draw call | 8.9 % | 0.86 | 3.4 | BindWholeStreams, BindTargets, the draw call, FastDrawLocked's binding lines |
| Float and shared constants | 6.3 % | 0.61 | 2.4 | PushFloatConstants 4.9 %, PushSharedConstants 1.1 % |
| Other emulation, targets, content hashing | 8.4 % | 0.83 | 3.3 | render-target bookkeeping, ContentHash64, texel-step words |

The steady state is the cost, not the hitches: the same split holds in the driven Tokyo run (9.22 us a draw: geometry
30.2 %, pipeline and state 13.9 %, textures 12.9 %, replay 11.2 %, native 8.7 %, constants 7.1 %). The counters say how repetitive the work is: in the race's last window 607,763 of 607,975 draws took the
fast path, 108,110 pipeline lookups hit and 219 were made, 389,947 render states were all found by content (0 new),
89.6 % of texture slots were answered by the slot's last value; 56 % of draws were answered by a resident mesh object
(72 % of those after re-proving its copies), 68 % drew from whole-buffer copies and 32 % from ranges (dynamic data,
written each frame).

## The ideas

### 1. Draw packets: translate once, replay many (the largest)

**Today** every draw is translated again: the pipeline key from the 360's render state, the texture slots from the
fetch constants, the vertex streams from the fetch constants and stream sources, the viewport from the 360's
conventions, then the host commands recorded and played by the stage. The caches make each step a lookup, but it is
still dozens of lookups and compares a draw, and the answers are almost always the ones of the same draw a frame ago.

**The idea:** a draw packet is the host translation of a draw: the pipeline, the texture handles, the vertex and index
bindings, the targets, the viewport and the scissor, recorded once as a deko3d command list (`dkCmdBufFinishList`) and
played with one `dkCmdBufCallList` (the API is in devkitPro's deko3d.h). The constants stay outside the packet (idea 3).
A packet is found by the draw's identity: what the capture already knows. The game thread's capture records which
64-byte chunks of the D3D device changed before each draw; the render thread keeps, per chunk, a version number that
moves when the chunk's content does. A draw whose shaders, render-state chunks, fetch-constant chunks and stream sources
are at the versions its packet was built with replays the packet, without translating anything. In-frame first (the
draw before had the same non-constant state: a run of objects with only matrices changing), then across frames (the
packet table keyed by the versions, with the frame's draw order as a hint for where to look first).

- **Removes:** most of pipeline and state (1.26 us), textures (1.18), the binding emulation of geometry, the targets'
  bookkeeping, and much of the native recording (one call instead of the binds): for a hit, an estimated 3.5-4.5 us of
  the 9.65. The stage thread (9.4 % of core 3) records less too.
- **Exact:** a packet replays only when every input it was built from is at the same version; the versions move with
  content (the capture's chunk compare), and the resources a packet names (textures, meshes) carry their own write
  generations (idea 2).
- **Game thread:** nothing new: the chunk versions are the render thread's own, derived from the capture's change masks.
- **Risks:** the hit rate in heavy, changing scenes (to be measured first, phase 0); packet memory (a few hundred bytes
  each, thousands of them: a few MB); invalidation when a texture or target is remade (a generation per resource);
  `dkCmdBufCallList` costs on the GPU side (a call in the command stream; measure).

### 2. The MMU instead of store cards

**Today** every guest store outside the stack also zeroes its 4 KB page's card byte (`REX_CARD`, the copies' rule:
compare, load, maybe store), and the render thread proves its cached vertex and index copies by reading those cards at
each draw (PagesClean 4.1 %, part of WholeGeometryTry and MeshObjectHit, content hashing where there are no cards).
PGR4's census run counted 14.0 G card marks (docs/pgr4-near-exact.md, #38).

**The idea:** once a copy is made, its guest pages are made read-only
(`svcSetProcessMemoryPermission`; the SDK already does this for watched pages: sdk/src/core/guest_memory_switch.cpp, with
unmapping as its fallback). The first store to such a page faults; the handler moves the page's write generation, makes
the page writable again and resumes the store. A cached copy, mesh object or texture then proves itself by comparing one
generation number, not by reading cards. Pages that fault every frame (the 32 % of draws from ranges: dynamic data) are
marked dynamic and left writable; their draws keep the copy path (idea 4).

- **Removes on the render thread:** PagesClean, the proofs inside the geometry functions, the content hashing, the
  texture memo's per-frame checks: an estimated 0.8-1.2 us a draw.
- **Removes on the game threads (a bonus):** if every reader of cards moves to generations, the generated code can be
  built without card marks (`REX_STORE_CARDS_OFF`): every non-stack guest store gets cheaper on every game thread. The
  size of that is not known: phase 0 measures it.
- **Exact:** a store faults before it lands, so the generation moves before any later draw reads it: the same guarantee
  as the cards (every write before the draw call is seen).
- **Risks:** whether Horizon allows permission changes on the guest views (the SDK tries once and falls back to
  unmapping, which is far too slow: 108,000 faults a second at ~9 us measured once); a fault costs ~9 us, so a page
  written often must stop being protected after its first faults; 4 KB pages shared between vertex data and game state
  fault for nothing (the dynamic marking takes care of it); the CRT memcpy/memset hooks that mark cards (port 339) must
  keep working.

### 3. Constants read where the capture put them

**Today** the game thread's capture (MarkedDelta, QueueDraw, CaptureDelta and the rest: about 15 % of a core on the
main game thread, all of its work) copies the changed constant groups, and the render thread copies them again into push constants (PushFloatConstants and
PushSharedConstants, 0.61 us a draw; the race pushed ~125 bytes of float constants a draw).

**The idea:** the capture's constant blocks live in GPU-visible memory (the same writes, another destination: no new
game-thread work); the render thread gives each draw a small table of where its 16 constant groups are (64 bytes, or a
packet's table with one entry changed), and the translated shaders read `c[i]` through it. The ring cleaner (core 2)
cleans the capture's lines before the GPU reads them, as it does for upload memory today.

- **Removes:** most of the 0.61 us, and the stage's push-constant commands.
- **Exact:** the same bytes, read by the GPU instead of copied.
- **Risks:** an indirection in every constant read in the shaders (GPU time: the race's GPU has ~1.5 ms of headroom
  to 33.3 ms); the capture's memory must outlive the GPU's frames-ahead (it is a ring: size it for the frames in
  flight); a shader recompile of the whole cache (the DKSH cache and the pipeline list start again).

### 4. Geometry on the GPU

**Today** the render thread converts vertex data to host formats (ConvertVertices 3.5 %, the copies in the
unattributed 9.7 %), keeps converted copies (whole buffers, ranges, mesh objects) and proves them.

**The idea:** two halves.
- **Static geometry** (mesh objects, whole buffers: 68 % of the race's draws) stays resident in host buffers; with
  ideas 1 and 2 a draw of it costs a generation compare and a packet call.
- **Dynamic geometry** (ranges: 32 %) is copied raw: a memcpy of the guest bytes, no conversion. The translated vertex
  shader fetches the 360 format itself from a storage buffer (byte swap and unpack in the shader, what the 360's vfetch
  did). Zero-copy is not possible for it (the GPU runs frames behind the game, which rewrites these buffers after its
  own fences, and the Switch's GPU does not see the CPU's caches: render-thread-plan.md), but a raw copy is a fraction of
  a conversion.

- **Removes:** ConvertVertices, the format logic of the stream setup and a part of the copies: an estimated 0.5-0.8 us
  a draw on average (more for the dynamic draws themselves).
- **Exact:** the shader must produce the same attribute values as the CPU conversion (integer unpacks and byte swaps
  are exact; normalised and float formats need the same rounding: checked format by format against the CPU path, the
  CPU path kept as the fallback).
- **Risks:** a vertex-shader change in the shader translator (every game's shaders); GPU time for the unpacks (small,
  measured); the cache of compiled shaders starts again.

### 5. A leaner hand-over

**Today** every captured draw is one ring item: the render loop polls, dispatches and rebuilds the draw's device view
(RunCaptureItem, DeviceForDraw, the loop: 1.11 us a draw).

**The idea:** with packets, a draw that replays needs only its chunk versions and constants from the capture, not a
rebuilt device view; the rebuild is done only for draws that miss. Items handed over in batches (the game thread already
fills a ring: a batch is its slots up to the next flush, nothing new on the game thread).

- **Removes:** an estimated 0.4-0.6 us a draw.
- **Risks:** small; the exactness rules of the ring stay (render-thread-plan.md's A/B 466, 469).

### Considered and set aside

- **Translating at the D3D call on the game thread (DXVK-style):** moves the renderer's state and work onto the game
  thread, which the user does not want (it is the limit in many games; render-thread-plan.md, A/B 477).
- **A second render thread:** the race used ~89 % of cores 0-2 and ~96 % of core 3; there is little free CPU to spread
  onto. Removing work comes first.
- **Merging draws:** changes the game's draw order and blending; not exact in general.
- **Zero-copy dynamic vertex data:** see idea 4.

## The end state (estimates)

| Area | Today (us a draw) | After (us a draw) | What is left |
|---|---|---|---|
| Geometry | 2.86 | 0.8-1.2 | raw copies of dynamic data, misses, new meshes |
| Pipeline and render state | 1.26 | 0.15-0.3 | packet misses |
| Textures | 1.18 | 0.15-0.3 | packet misses, new textures |
| Capture replay | 1.11 | 0.5-0.7 | the ring and the versions |
| Unattributed (copies) | 0.94 | 0.4-0.6 | the raw copies |
| Native | 0.86 | 0.5-0.8 | a list call a draw, the binds of misses |
| Constants | 0.61 | 0.1-0.2 | the group table |
| Other, targets, hashing | 0.83 | 0.3-0.5 | target bookkeeping of misses |
| **Total** | **9.65** | **3.0-4.5** | |
| **St Petersburg, ms a frame** | **38.5** | **12-18** | |

These assume packet hit rates near today's cache answers (85-95 % of draws in steady driving) and that the MMU path is
available. Phase 0 measures both before anything is built.

## The plan

Every step is measured the same way: in-run A/B (pgr4-nx's targets from 478; check
`grep -rnE "g_ab_off_plain [!=]= NNN"` first) in Quebec's start, and the driven Tokyo run
(tools/pgr4_drive_minimap.py, 7 minutes, us a draw), plus a St Petersburg run for the heavy scene. The PGO profile is
trained again after each step that changes the draw path (docs/building.md), before judging it.

| Phase | What | Gate to go on | Estimated gain |
|---|---|---|---|
| 0. Measure (no behaviour change) | (a) a coherence census: for each draw, would a packet built last frame (or for the draw before) have replayed: hit rate by scene; (b) does `svcSetProcessMemoryPermission` work on the guest views on the console (one call, the SDK's own try); (c) the card marks' cost on the game threads (a build with the generated tree's marks off, a static scene, game-thread samples); (d) the GPU's headroom per scene | a hit rate of 80 % or more; the permission call works | none |
| 1. In-frame packets | a draw whose non-constant chunks are at the draw before's versions replays its translation (an extension of today's fast path, no recorded lists yet) | us a draw down, pixels identical | 10-20 % |
| 2. Recorded packets across frames | the packet table, `dkCmdBufCallList`, resource generations | hit rate as phase 0 said | a further 20-30 % |
| 3. The MMU's generations | read-only pages, the fault handler, dynamic marking; cards kept and compared in a check build | faults a second small; proofs gone | 8-12 % |
| 4. Constants in place | the capture's blocks GPU-visible, the group table, the shader change | GPU time within headroom | 5 % |
| 5. Dynamic vertex data in the shader | raw copies, vfetch in the vertex shader, format by format against the CPU path | identical attributes | 5-8 % |
| 6. Cards off in the generated code | once nothing reads cards: a code generation without them | game-thread samples down | the game threads: phase 0(c) says |
| 7. Batched hand-over | items in batches, rebuilds only for misses | | 4-6 % |

Phases 1-2 are the core and come first: they need nothing from the others and carry half the gain. Phase 3 is the
riskiest (the kernel's permissions) and is decided by phase 0(b). Phases 4-5 change the shader translator, so they share
one shader-cache restart. Each phase is its own commit series with its A/B. All of it lives in the renderer, the shader
translator and the SDK, not in PGR4's code; how far that makes it universal is the next section.

## How universal

The code is universal: nothing in it names PGR4. What a game gets from it is not the same everywhere.

| Idea | Runs for | What the gain depends on | Where it does less, or nothing |
|---|---|---|---|
| 1. Draw packets | every game on Renut | how much the game's draw stream repeats: in-frame (runs of draws changing only constants) and across frames (the same scene drawn again) | UI-heavy scenes: Katamari's draws change nearly every field group (87-88 %, katamari-notes.md), so in-frame packets rarely hit there, though across frames they can; games whose draws come from recorded command buffers (N&B) need the packets in that replay path too; the PC build has no `dkCmdBufCallList` (Vulkan's secondary command buffers would be its equivalent) |
| 2. The MMU's generations | console builds of every game | how the game lays out what it writes: vertex data sharing 4 KB pages with game state faults for nothing and turns dynamic | Ryujinx does not deliver data aborts to homebrew (sdk/src/core/guest_memory_switch.cpp), so the cards (or hashing) stay as the fallback there, and the "cards off" code generation (phase 6) is for console-only builds; builds already without store cards (`BANJO_GEN_STORE_CARDS` off, which hash instead: usf4-nx's 11.3 GB hashed every 10 s before port 476) gain more |
| 3. Constants in place | every game on Renut | how many constants a draw reads, and the GPU's headroom | GPU-bound games: the indirection costs GPU time they do not have (keep it behind its key) |
| 4. Dynamic vertex data in the shader | every game on Renut, format by format | how much of the game's geometry is rewritten each frame | formats not yet done in the shader keep the CPU path; GPU-bound games, as in 3 |
| 5. A leaner hand-over | every game on Renut | the draw count | none |

- **Which games gain most:** render-thread-bound games with thousands of draws and steady scenes: racing games,
  open cities (PGR3, PGR4, Blur). A game limited by its game threads or its GPU gets a cheaper render thread but little
  more fps, except through idea 2's game-thread side.
- **Which ports it does not reach:** ports drawing through a renderer of their own instead of Renut's D3D emulation
  (Mass Effect's native renderer, app/src/me/masseffect), and the PC build's backend for ideas 1-2 until it has its own
  versions.
- **Where it belongs:** in the base (renut-ultimate), so every port on it takes it with a sync; built and measured here
  first, then handed to the base, as the base's process asks.
- **Phase 0 per game:** the coherence census and the card-mark cost are the per-game numbers; they decide, game by game,
  which keys to turn on.

## Rules kept

- **Exact:** every replay is gated on versions that move with content; every GPU-side conversion is checked against the
  CPU path it replaces. Pixel-identical unless the user decides otherwise.
- **No new game-thread work:** the capture writes what it writes today (idea 3 changes where, not how much); idea 2
  can take work off the game threads.
- **Universal code, measured per game:** nothing PGR4-specific; each idea behind its own key, on by default only where
  the measurements say so (section "How universal").

## What this does not touch

The GPU (31.8 ms in St Petersburg, the next limit once the render thread is under it), the game threads' own code
(PGO's smaller gain there: docs/render-thread-plan.md), the first-visit shader and pipeline building (the race's 100-400
ms spikes: a load-time prebuild from the pipeline list would be its own plan), and the game's synchronous save (1.4 s).
