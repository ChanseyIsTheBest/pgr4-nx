# Project Gotham Racing 4 port: notes

This file records the port: what each step found, with its evidence. The project starts from a copy of the ultimate
base (`D:\renut-ultimate\base`, renut_nx_ultimate_base at 3551a0bd, ports 1-550: its files, not its history),
read-only. The method docs are renut-nx's (`D:\Banjo kazooie port\banjo-nx\docs`). The nearest port is **Project
Gotham Racing 3** (pgr3-nx, `D:\projectgothamracing3\pgr3-nx`, read-only): the same studio (Bizarre Creations), the
same engine two years earlier, the same bonus-game arrangement. Its notes (`docs\pgr3-notes.md`) list the problems this
port is likely to meet again; the prompt (`D:\projectgothamracing4\pgr4-porting-prompt.md`) names them as pointers,
and each section below says whether PGR4 had them. Blur (blur-nx, `D:\blur\blur-nx`) is the studio's later engine.

The request (2026-12-04, 09:15 AEST): port Project Gotham Racing 4 to the PC and the Switch from the ultimate base, the
Switch the main goal, in pgr3-nx's own session (the user: "I'd prefer if you work on pgr 4 in this session"); work
uninterrupted until 09:15 AEST on 2026-12-05; the PC and Ryujinx only (no console, nothing on its SD card, until the
user says so); both executables (default.xex and gw.xex, Geometry Wars: Waves); the title update and the DLC ported; a
package for the console by then. The progress log is [pgr4-progress.md](pgr4-progress.md).

## Decisions (made without asking, as the request said)

| What | Decision | Why |
|---|---|---|
| Game files | `D:\projectgothamracing4\game` (`tools/extract_iso.py` of the region-free disc: 1,033 files, 5.8 GB on disk), outside the repo | the request |
| Title update | `D:\projectgothamracing4\update` (`tools/stfs_extract.py`): `default.xexp`, `gw.xexp` and `Pgr4TitleUpdate.bin`; the two patches copied beside their executables in the game folder (the generator applies `default.xexp`, the runtime a sibling `<xex>p`) | the request: generate from the patched images (pgr3-nx's method) |
| DLC | `D:\projectgothamracing4\dlc_packs\vehicle_pack_1` (93 files: cars and bikes, `.pak_hrd`, `.baf` engine banks, `.dsh` dashboards) | the request |
| `app/assets` | a junction to `D:\projectgothamracing4\game` | no second 6 GB copy (D: had 11 GB free) |
| Internal project name | `renut` (as the base and pgr3-nx) | the base's CMake, post-codegen passes and renderer glue name `renut_*`; the NRO, its title and the SD folder are pgr4-nx |
| Untracked build inputs | copied from the base's working tree: DXC (`dxc-bin/bin`, `lib`), SDL3's GPU shaders (`.hlsl`) and the other git-ignored third-party files, the host shader tools (`out/glslang`, `out/deko3d_tools`), the base's built generator (`sdk/out/win-amd64`) | git-ignored in the base (pgr3-nx's list) |
| Katamari's layer | taken out by replaying pgr3-nx's strip commit (15193a2c) with the names changed: the lists, PGO profiles, stage diagnostic, WMV movie hook, DLC unlock-pack list, its tomls, configs and icon | the request |
| Player toml | `pgr4.toml` beside the NRO (`app/pgr4_switch.toml`), the built-in settings `app/pgr4_switch_defaults.toml` | the base's design |
| Icon | a plain placeholder (`tools/switch/icon/pgr4_icon.jpg`: the name on a gradient, no game art) | the user can replace it |
| NRO | "Project Gotham Racing 4", ChanseyIsTheBest, 0.1.0 | below 1.0 until the user's console test |
| `vupkd3d_packed64_exact` | on from the first generation (pgr3-nx's SDK change, 53227b0c, applied to this SDK) | PGR3's animation keys were NORMPACKED64; the default form exploded its skeletons |

## The game (2026-12-04)

- Disc: XGD2, region free, 7.8 GB image, 1,033 files, 6.19 GB (5.8 GB on disk). The layout: `Game\Areas` (17 `.stream2`
  3.86 GB, 34 `.pak`, 90 `.bpr` "BZR2"), `Game\Audio` (115 `.wma` 611 MB in `Music0` / `Music1`; 153 `.baf` "BANK" banks
  with `.dat` "AOBJ" beside them; no XACT `.xwb`), `Movies\` (13 Bink 1 "BIKi", 404 MB, `PGR4_intro.bik` 181 MB),
  `Game\Cars` (123 `.pak_hrd` "ENDI"), `Game\Objects` (40 `.gm3`), `ai.pak` ("\0KAP", 108 MB), `Camera\`, `loc\`, `UI\`,
  `gw\` (Geometry Wars: Waves: `GW_Waves.baf`, `GW_Waves.dat`, `GW_Waves_Music.baf`, `retrobizarre.tga`).
- `default.xex` (12,431,360 bytes): title **4D5307F9**, media id 5A381A4E, version 0.0.0.1; base `0x82000000`, entry
  `0x8267CA00`, image 14,090,240 bytes; AES + basic compression.
- XDK: every static library **2.0.6132** (XAPILIB QFE 2; D3D9, D3DX9, XAUD, XMP, XHV, XONLINE, XGRAPHC, XFFB). D3D9 as a
  library, not D3D9LTCG (as PGR3). Imports xam / xboxkrnl 2.0.6132 (min 2.0.5766).
- The PE header's ImageBase is `0x82000000` (PGR3's said `0x00400000` and three post-codegen tools needed a fix; not
  here). Sections of the patched image: `.rdata` `82000600-822591B0`, `.pdata` `82259200-82282688`, `BINKBSS`, `.text`
  `82290000-829F520C`, `BINK` `829F5400-82A0583C` (the Bink library's code), `.data` `82A10000-82CAE25C`, **`.XBMOVIE`**
  `82CAE400-82CAE40C` (new against PGR3), `BINKDATA`, `.XEXID`, `.idata`, `.XBLD`, `.reloc`.
- `gw.xex` (978,944 bytes): Geometry Wars: Waves, title 4D5307F9, entry `0x8205A5A8`, XDK 2.0.6132 (D3D9, D3DX9,
  XGRAPHC, XNET, XONLINE, XMP).

### The title update (2026-12-04)

- Package `TU_16L61VP_0000004000000.00000000000G1`: "Project Gotham Racing 4 Title Update #2" (LIVE, title 4D5307F9,
  content type 000B0000, 432 blocks; its folder is named after the media id 5A381A4E), three files: `default.xexp`
  (1,564,672 bytes), `gw.xexp` (157,696 bytes) and **`Pgr4TitleUpdate.bin`** (38,356 bytes, a data file: who opens it
  is to be found).
- The generator: "XEX patch applied successfully: base version: 0.0.0.1, new version: 0.0.2.1", "0 function table
  entries written again". The patched executable: version **0.0.2.1**, file time 2008-02-01 20:19:04 UTC, image
  `0xE50000` (14.3 MB).

### The DLC (2026-12-04)

- "Vehicle Pack 1" (LIVE, title 4D5307F9, content type 00000002, 7,582 blocks; in the folder "Premium Challenge Pack"):
  93 files: `credits.txt`, `Data\` (cars and bikes: `.pak_hrd`, `.dat`, `_game.dat`, `.baf` engine banks, `dash\*.dsh`,
  `cartextures.pak`) and a `strings\VehiclePack1Strings.loc` a language.

## Code generation (2026-12-04)

- Config: `app/renut_config.toml`, the base's codegen keys that need no per-game audit, and `vupkd3d_packed64_exact`.
- First run (17 s): four "target not in any function", each a function reached only by a tail branch: `0x829F75A0` (a
  setter after a virtual-call thunk), `0x829191D0` (a this-adjusting thunk, pgr3-nx's `0x824131F0` shape), `0x8254B090`
  (a case body), `0x824DAB48` (a bare `blr`). Declared (`app/config/renut_funcs.toml`).
- Second run: three "Unresolved b target", pgr3-nx's `0x824658E4` shape each time (a frame-pointer function with its two
  catch funclets inline before its epilogue; the body's `b` over them): the epilogues `0x82739968`, `0x8277BA24`,
  `0x8278AECC` declared with `share_registers`. Then 269 files, 22 s, no error.
- **Pointer sweep** (`tools/pointer_fixpoint.py`): 18,844 gaps, 91 candidates, 75 accepted (16 without code), fixpoint
  in pass 2. **Gap sweep** (`tools/gap_sweep.py`): 862 candidates, 86 accepted, fixpoint. The pointer sweep again: 0
  new. `tools/override_labels_check.py`: 1 suspicious of 161, `0x825CC2E8` (`li r3,0; blr`) after a `bl`: it is right
  (the data at `0x821E1FAC` is a table of handler / name pairs; `.pdata` ends the function before it at `0x825CC2E8`, its
  last instruction a call that does not return).
- **Built pointers** (`tools/built_ptr_scan.py`, port 191): 0 candidates (34,110 functions registered, 21,137 `.pdata`
  functions).
- **Jump tables** (`tools/switch_check.py --gen app/generated --code 82290000:82A0583C`): 1,401 `bctr` (768 absolute,
  606 indirect, 17 half, 10 byte); 795 switches and 286 indirect calls generated; truncated 0, wrong targets 0, missed
  0. Six with no bound the checker reads, each checked by hand: `sub_82730280`'s four (unoptimised code: the index
  stored and reloaded, `cmplwi cr6,r11,90 / 3 / 11 / 31`: 91, 4, 12, 32 cases generated), `sub_828E6958` and
  `sub_828E77E0` (`cmplwi cr6,r11,7; bgt`: 8 cases, 8 generated; pgr3-nx had the same two in its zlib).
- **setjmp / longjmp** by shape: setjmp `0x828DE260` (the hook word check `lis r4,0x82CB; lwz r0,-7600(r4); bnectr`, then
  `stfd f14,0(r3)` ..., the image's only one), 6 callers; longjmp `0x828DE7E0` (`lfd f14,0(r7)` at +0x3C, the only one),
  6 call sites. pgr3-nx's same code.
- **Register diet** (all on, `non_volatile_as_local_keep = ["v64-v127"]`). `tools/non_argument_audit.py
  --noreturn=828DE7E0` on code generated WITHOUT the options: ENTRY 1,062 (the save / restore helpers, kept by name; 843
  MSVC unwind funclets `addi rN,r12,-N`; the stack probe `neg r11,r12`), RET 10, HANDOVER 0: 844 + 16 functions kept
  (`tools/diet_keep_list.py`). `tools/read_before_write.py` on code generated WITH them: 16, none needing
  `share_registers`: setjmp and its six callers' `env.*` copies (the generator's), six `mfcr` that keep only the bit of
  the compare just made (`fcmpu cr6` ... `mfcr; rlwinm ...,27,29,29`), two `xor r30,r30,r30`, and `0x828F6A34`, two data
  words before `0x828F6A3C` (a pointer and a zero) that the generator's gap fill decoded as a one-instruction function
  (nothing calls or points at it). `--with-option`: one HANDOVER, `sub_826E92A0` -> `sub_826FD5C8` r11, both setjmp
  callers: the callee's only read of r11 is the generator's `env.r11 = r11` save (pgr3-nx's case exactly).

## Renut at PGR4's addresses (2026-12-04)

The base's Renut stands at Beautiful Katamari's XDK 2.0.5632; PGR4 is 2.0.6132 QFE 4. Unlike Project Gotham Racing 3
(2.0.2099, which needed Ridge Racer 6's older layer and about thirty functions bound by hand), PGR4 is close to the base:
its hooks moved by signature, and its device layout is Halo 3's (the one ported game of the same XDK: halo3-nx,
`D:\halo 3\halo3-nx`, 2.0.6132 QFE 0; the user's pointer, "check if any game already matches the same XDK").

**The hook map** (`tools/renut_hook_remap_pgr4.py`, its evidence on each moved line):

- `tools/xdk_sigmatch.py find` with the base's tables: Katamari's (5632) 244 leads, 79 not found; Poker Smash's (6534)
  218 leads, 108 not found; both on one address for 176 hooks; nine differ, all render-state getters (`lwz r3,N(r3); blr`
  with the fields moved, as the tool warns).
- The state tables: render `0x82A640D0` (101 rows) and sampler `0x82A64590` (20 rows) against Katamari's `0x82AD8E48` /
  `0x82AD9308`: every row's default equal; 222 state hooks named by their rows, 204 agreeing with a lead, none
  disagreeing (the nine getters settled).
- `tools/d3d_align.py` (the two Direct3D blocks aligned by order and shape, Katamari `824A0000-82560000`, PGR4
  `826B8000-826E0000`): Swap 0.99, SynchronizeToPresentationInterval 0.99, Present 0.95, Resolve 0.90, SetRenderTarget /
  SetDepthStencilSurface / SetIndices 0.97, SetStreamSource 0.99, the gamma setters 1.00.
- The rest, by a single table's lead inside its link-order window (the PGR4 addresses of its placed neighbours in
  Katamari's order) and the best `tools/renut_sigmatch.py` score there (18), the best score in the window with no lead
  (10), or the best over the block where the order moved (16): every one with its scores in the tool. BeginTiling
  (`0x826D1C38`, 0.71) and EndTiling (`0x826D20D0`) both load the full viewport `0x821F1D38` (Katamari's `0x820FAEB4`
  bytes, `{0, 0, 0xFFFF, 0xFFFF, 0, 1}`, the only copy); Direct3D_CreateDevice (`0x826CD270`, 0.66) allocates 22400
  bytes, Halo 3's device size.
- Katamari's out-of-line SetTexture (`D3DDevice_SetTexture_Inline`) has **31 identical copies** in PGR4's game code: each
  bound to the same handler.
- 320 moved, 2 not linked (DrawIndexedTessellatedVertices; D3D_XenonGpu_Initialize, which the Halo 3 table places, below);
  351 bound hooks on 351 addresses; `tools/hook_collisions.py --only-starts`: the one other hook at a function start here
  (me_ring_wait.cpp's `0x82634740`) is not built (`KATAMARI_BANJO_ADDRESS_HOOKS` 0).
- Imports: GetCurrentThreadId `0x826A4880` (`lwz r11,256(r13); lwz r3,332(r11); blr`, the only one), XMemFree `0x826A8B00`.
  Data: the state tables, the format table `0x821F1DA8` and D3DCAPS9 `0x821F22C8` (Katamari's bytes, the only copies),
  the full viewport, the build qword `0x82A646D8` (`0x0002000017F44004`), the VdGlobalDevice slot `0x82000898`
  (D3D_LockResource's `lis r31,0x8200; lwz r10,2200(r31)`, Katamari's 1872).
- **Checked against Halo 3** (same XDK, so its table's hits are places, not leads): `tools/xdk_sigmatch.py hooks` on
  halo3-nx's bound hooks (327 signatures, `out/xdk_2.0.6132_halo3_sigs.json`), found in PGR4: 319 once, 2 more than once
  (SetGammaRamp / SetPWLGamma share a signature; the alignment had told them apart), 6 not found. **313 of the 313 hooks
  both bind are on the same address; none differ.** Halo 3 binds six that this map left out: D3D_XenonGpu_Initialize
  (`0x826E1620`), Begin / End / RunCommandBuffer (`0x826D5D20`, `0x826D6468`, `0x826D6610`), its command buffer Persist
  (`0x826D5A90`) and XGRegisterPixelShader (`0x826C9DF8`). Katamari never calls them (the base has them unhooked); PGR4
  calls each (1, 1, 1, 2, 2 call sites).

**The device layout** (`tools/renut_device_offsets_pgr4.py`, halo3-nx's tool and zones): against Katamari's, no shift up
to +13428, +8 for +13480..+22248, +16 from +22252, the allocation 22400 bytes. Measured on this game too
(`out/layout_measure.py`: the hook map's 74 Direct3D pairs of equal length, every D-form displacement that differs):
122 offsets unshifted up to 13440, +8 from 13492 (the command buffer, Halo 3's 13492 -> 13500) to 22248, +16 at
22260-22264 (the behavior flags), and CreateDevice's `li r3,22400`: Halo 3's zones. 49 lines moved; the named constants'
own definitions with them; `kDeviceOffsetViewport` (`0x3160`) is below the first zone.

## Found ahead of their steps (2026-12-04)

- **The title update's data file**: the game opens `UPDATE:\Pgr4TitleUpdate.bin` (the string at `0x821B5D58`); the SDK
  mounts `update_data_root` as `update:` (sdk/src/system/runtime.cpp), so it goes in the update folder beside the
  game's (the installer's `update/`).
- **Geometry Wars**: `GAME:\gw.xex` at `0x821E22C0`, as in PGR3 (its launch through XamLoaderLaunchTitle to be read).
- **The movies**: `movies\pgr4_intro.bik`, `movies\dolbysting.bik`, `movies\ms_games.bik` (`0x82004230`...) and
  `GAME:\Game\Areas\%s.bik`. The Bink library is PGR3's version: the video decode PGR3's H.265 hook binds
  (pgr3-nx `sub_824F9E48`) is **`sub_829FE458`** here (the same struct signature, 127 instructions) and its caller
  (`sub_824F3188`, whose bulk copy the hook turns off) **`sub_829F7798`** (field signature 0.89, 360 instructions both).
- **Halo 3's other 6132 fixes**: the base carries most of them (docs/ultimate-fixes.md rows 12, 20, h1-h4, 25-27, 30,
  67). Not here: D3DVertexShader_Bind (Halo 3's first-release form, `sub_825C1A60`): PGR4 does not link it (no function
  over 0.32 in the whole image); Halo 3's begin-constants hook (`sub_82181140`, the game writing c16-c227 into the
  ring): no counterpart over 0.37. To watch for: meshes with another mesh's transform (the symptom it fixed).
- **The shaders**: 361 vertex and 639 pixel containers in the patched image (980 distinct), against PGR3's 305.

## The shaders on the PC (2026-12-04)

The first PC build (Renut, Vulkan and D3D12) translated 980 shaders; **158 failed** (131 SPIR-V only, 27 DXIL too). The
translator run again on those 158 with an HLSL dump (`XenosRecomp <in> <out> shader_common.h <dump>`):

| Inputs or interpolators | Shaders | Fix (a port switch in this tree's translator, on here) |
|---|---|---|
| NORMAL2 with no `vk::location` (DXC: "partial explicit stage input location assignment") | 122 vertex | `RENUT_VERTEX_INPUT_NORMAL2` 1: location 29, pgr3-nx's row (PGR3's engine read it too) |
| POSITION5 and POSITION6 with no location (no POSITION7) | 24 vertex | `RENUT_VERTEX_INPUTS_POSITION5_6` 1 (new): locations 30 and 31. asura-nx's POSITION5-7 rows take 29-31 and cannot be on with NORMAL2; these fill the 32 inputs |
| TANGENT1 passed from the vertex to the pixel shader (`oTangent1` / `iTangent1` undeclared) | a few of each | `{ Tangent, 1 }` in the interpolators, last (every other keeps its location); `RENUT_INTERPOLATOR_TANGENT1_OFF` leaves it out |

The 158 again with the fixed translator: 0 errors. The host reads the same table (render/vertex_format.cpp), so its
input layouts follow. For the base: the POSITION5-6 rows and the TANGENT1 interpolator are port switches it could carry
(off by default), as it carries pgr3-nx's NORMAL2.

**The geometry shaders follow the interpolators** (2026-12-04, boot2): with TANGENT1 the vertex shaders' outputs moved
the point coordinate and size up a register, and the host geometry shaders (`shaders/host/rectangle_list_gs.hlsl`,
`point_sprite_gs.hlsl`, and their `_noclip` forms, which include them) still had the old list: every rectangle-list
pipeline failed on D3D12 (8 pipelines, all with the full-screen vertex shader `38D08AC51498648C`, about 420 draws a
second not drawn on the driver screen). `float4 tangent1 : TANGENT1` after `position2` in both structs, copied by
`Out` and by the rectangle's fourth corner: 0 pipeline failures since. Whoever turns TANGENT1 on in a translator
changes these two files with it (halo3-nx did the same for POSITION2).

## Boot to a race on the PC (2026-12-04)

boot3 (250 s, `--update_data_root` the title update, A pressed through): the intro movies, the title, a new profile
(Select Driver), the main menu (Single Player), Catch Me If You Can's first event (Street Race, Silver), and the race
at St Petersburg's Palace Square: the grid, the start lights, the HUD, the opponents leaving. 30 fps on the PC. The
run-time shaders not in the cache (10: the menu and the race) are captured to `app/out/pc/shader_capture` and the next
build takes them. Errors: `XMPGetInfo` (the music player, step 8) and `ResolvePath(\Device)` once.

race1 (340 s, the right trigger held from 170 s, no steering): the race started and the car went round on the walls
to lap 3 of 4 before it stuck against a barrier; the lap timer, the kudos, the gears, the speed, the crowds, the
motion blur. 0 pipeline failures, 0 shaders missing from the cache (the 10 boot3 captured are in), 0 draws not
drawn. The PC's race: the GPU 8.8 ms a frame on average, the render thread 6.5 ms. The music plays through XMP
(`Music0\NatachaAtlas-Bathaddak.wma`, song 1 of 4) and the sound through SDL with no missing frames. `XMPGetInfo` is
unimplemented (twice, at the front end): step 8.

## Geometry Wars: Waves (gw.xex) (2026-12-04, pgr3-nx's method)

**How the game starts it and how it returns (read from both executables' code):**

- PGR4: `sub_825CC2B8` (reached through a function pointer: the arcade machine's menu action) calls `sub_826AD928`,
  sets one byte of launch data (`XamLoaderSetLaunchData(0x821E22D0, 1)`: '2') and calls `sub_826B1828`
  (the XDK's launcher: "" and the dashboard names compared, then `XamLoaderLaunchTitle`) with `GAME:\gw.xex`
  (`0x821E22C0`).
- gw.xex sets its launch data (`sub_8203C690`, `sub_82037AA0`, `sub_82033CD0`) and launches `GAME:\default.xex`
  (`sub_82059A50`). It imports no XamLoaderGetLaunchData.
- PGR4 reads launch data at its start (`sub_8267DDA8`: XamLoaderGetLaunchDataSize / GetLaunchData), but keeps it only
  when it starts with `CDX1` (`0x43445831`, a kiosk's): after Geometry Wars it starts afresh, as PGR3 did.

**How the port runs both (one program, pgr3-nx's files with PGR4's addresses):**

- Code generation: `app/gw/gw_manifest.toml` / `gw_config.toml` (project "gw", the base's no-audit keys and
  `vupkd3d_packed64_exact`, no register diet), `tools/gw_codegen.py` (pgr3-nx's: the generator into `app/generated_gw`,
  then the names both trees define given a `gw_` prefix: 237 helpers and `xstart`; `PPCImageConfig` /
  `PPCFuncMappings` as `Gw*`). gw's code range `0x82030000-0x821449D4` does not meet default.xex's (`0x82290000-`).
  The title update's `gw.xexp` applies. 4,724 functions.
- The generator's two unresolved calls: this-adjusting thunks' tail targets after a neighbour's tail branch
  (`0x821228A8`, itself a thunk, and `0x8211B418`, an AddRef), declared in `gw_config.toml`.
- setjmp `0x82107CD0` / longjmp `0x82107890`: default.xex's shapes (the same 6132 C library; pgr3-nx's gw needed its
  pair at its first run).
- Sweeps (`tools/gw_sweeps.py`, pgr3-nx's): pointer sweep 19, gap sweep 40 (`app/gw/gw_overrides.toml`).
- Build: `gw_recomp` (an OBJECT library of `app/generated_gw`, its own PCH) in the program (`PGR4_GEOMETRY_WARS`, ON).
- `src/pgr4_title.cpp` (pgr3-nx's `pgr3_title.cpp`) chooses the executable at start: `relaunch_title.txt` beside the
  program (the SDK's loader writes it, `xam_relaunch_titles` = "gw.xex"), else `--pgr4_title=gw` (tests), else the game;
  `--pgr4_geometry_wars=false` is the fail-safe (the game again).
- Renut: gw.xex links PGR4's Direct3D (2.0.6132), so the same device layout. `tools/xdk_sigmatch.py`'s struct table
  of this port's bound hooks (356, out/xdk_2.0.6132_pgr4_sigs.json) finds 305 in gw.xex once each; by hand: the
  identical SetGammaRamp / SetPWLGamma pair (link order), D3DLineTexture_LockRect (between its PGR4 neighbours'
  twins, every word equal), 4 of the 31 out-of-line SetTexture copies (gw has 4). The 17 not found (the command
  buffers, tiling, DrawIndexedVertices, DrawVerticesUP, the bool constants, CreateVertexBuffer, the index buffer's
  Lock, InsertCallback, the thread ownership pair, XGRegisterPixelShader, ConstantBuffer_Unlock, BeginRingManual) are
  not linked: every unhooked function of gw's Direct3D range that the game calls is the same as an unhooked one in
  PGR4 (out/gw_ident.py), except **`sub_82060B10`, D3DDevice_SetBlendState**, which PGR4 does not link: bound to
  `Pgr4SetBlendState_hook` (pgr3-nx's native::SetBlendState; the XDK writes RB_BLENDCONTROL at +0x2938 /
  +0x2938 + 4 * (index + 7), BlendControl0-3 here). The map with each pair's evidence: `app/gw/gw_hookmap.json`.
- `tools/gw_renut_hooks.py` (pgr3-nx's) gives each mapped hook line a twin at gw's address (312 + SetBlendState) and
  makes the data the hooks read a choice on the running executable: the render / sampler state tables
  (`0x82155B70` / `0x82156030`), the format table (`0x82003770`), the caps (`0x82003CD8`), the full viewport
  (`0x82003620`), the VdGlobalDevice import slot (`0x82000528`), the build qword (`0x82156178`), and the two XDK
  functions the hooks call (GetCurrentThreadId `sub_82115D20`, XMemFree `sub_82115D00`). Each gw address was found by
  the same instruction of a hook's twin building it, and its bytes checked against PGR4's (the tables word for word,
  their code pointers aside). pgr3-nx's tool rewrapped the imports on a second run: fixed (a line already split is
  left alone).
- gw.xex's image holds no shader containers (its shaders are made at run time): the PC runs capture them.

**Where Geometry Wars stands (2026-12-04 12:00): it runs and draws on the PC (`--pgr4_title=gw`): the title, the
difficulty menu, the grid, the ship, the waves, the glow and particles, game over; 58 fps, the GPU 2.7 ms a frame.**
The PC runs, each fix with the run that showed it:

| Run | Symptom | Cause | Fix |
|---|---|---|---|
| gw1 | Access violation reading guest `0x8315DFE0` in CreateTexture (host backtrace: `tools/lldb_trap.ps1` + llvm-symbolizer) | Renut's `kGameNoLargePagesVa` (XPhysicalAlloc's no-large-pages flag) was **Katamari's** address, missed by the remap: in PGR4 it read an unrelated word (PGR4's image covers it), in gw.xex it is unmapped. The HiZ owner `kHiZOwnerVa` (`0x8315E830`) the same, and Renut **stored** into it (CreateSurface, D3DResource_Destroy): a word of PGR4's memory written | PGR4's own: the flag `0x82C8A81C` (XPhysicalAlloc `sub_826A8B30`: `lis r11,0x82C9; lwz r11,-22500(r11)`), the HiZ owner `0x82C8B0C4` (read and stored by CreateSurface `sub_826C8B18`, stored by D3DResource_Destroy `sub_826CF0C8`, Katamari's pattern); gw.xex's `0x8216F2A0` / `0x8216F2C0` the same way (choices in `tools/gw_renut_hooks.py`). Every other Katamari data address of `tools/renut_device_offsets_katamari.py` is remapped |
| gw2-gw3 | Silent exit at the first frames; under lldb an access violation reading host `0x7FF709000060` in `ShaderRegisters` (queued.cpp, a Begin*Vertices draw's capture) | The vertex shader record (Renut's records live in guest memory, host fields beside the header) had `entry` = `0x00007FF7_09000000`: its low word a big-endian 9 the game had stored at +0x28. gw.xex links **D3DVertexShader_Bind** (`sub_8206D4E8`, Halo 3's struct signature exactly, the five-argument form; PGR4 links none), unhooked: the XDK patched the shader object's fetch slots over the record | Bound to the base's `D3DVertexShader_Bind_flags_hook` (`tools/gw_renut_hooks.py`'s second gw-only line). Halo 3's whole table against gw.xex: nothing else it links is unhooked here |
| gw4 | 58 fps of draws, nothing presented (the capture: "no hay imagen del juego") | gw.xex's presentation parameters ask for the **automatic front buffer** (`InitializePresentationParameters: an automatic front buffer is not supported`); its Present resolves the back buffer into it and swaps it | pacman-nx's automatic front buffer (via pgr3-nx): `native::CreateFrontBufferTexture` (CreateTexture(Width, Height, 1, 1, 0, format, 0, 3)) set as `off::AutoFrontBuffer` |

The renderer library (`banjo_renut_gpu`) now gets line tables on the PC (`-gline-tables-only -gcodeview`, debug info
only), so a crash in it names its line; gw2's named only the function.

**The arcade machine's round trip on the PC:** gwtrip2: gw.xex's menu, "Return to PGR4", "Yes" (the dialog defaults
to "No"; its menus take the left stick): `XamLoaderLaunchTitle 'GAME:\default.xex', 2 bytes of launch data`, "'default.xex'
is carried by this program: starting it again", the new process loaded default.xex and its patch and played its
logos. gwtrip3 / gwtrip4: `relaunch_title.txt` naming gw.xex and PGR4's launch byte ('2') beside the program (what
PGR4's `sub_825CC2B8` leaves through the loader): Geometry Wars started. gw.xex imports no XamLoaderGetLaunchData, so
the byte stayed in `relaunch.bin`; `src/pgr4_title.cpp` now removes it when it starts Geometry Wars (gwtrip4: gone).
The Switch's relaunch is the homebrew loader's next load (port 205's): Ryujinx starts NROs without it, so the console
tests it (when the user allows console runs).

## The Switch build and Ryujinx (2026-12-04)

- The shader package (`tools/switch_shaders.ps1` on `out/renut_shader_dump`: the image's 980 containers and the PC
  runs' captures, 1,004): **1,004 of 1,004 compile** (368 vertex, 636 pixel). PGR3's fall-through blow-up does not
  happen here: the largest GLSL is 186 KB (`-Original`, measured before uam), against PGR3's 33 over 300 KB; its hash
  list (`tools/pgr3_no_fallthrough_hashes.txt`) matches none of PGR4's shaders.
- The NRO: `tools/build_switch.bat`, 63.2 MB, Geometry Wars' tree in it.
- Ryujinx: the port's own data folder `D:\New folder\ryu-data\pgr4` (from renut-ultimate's; `game_root` and `update`
  are junctions to the game and the title update), `tools/run_ryujinx.ps1` pointed at it, `out/ryu_test.toml`
  (captures every 15 s, the PC's presses later, the verify keys). **ryu1 (600 s): the logos, the intro, a new profile
  (the nationality screen with the driver model), the main menu, Catch Me If You Can's first street race at St
  Petersburg, the car driven to lap 2**, the HUD, the crowds. 10-11 fps in the emulator (its render thread 90 ms a
  frame: the emulator's CPU). Errors: only `XMPGetInfo` (twice) and `ResolvePath(\Device)`. 179 draws waited for a
  run-time uam variant ("BLOCKING"): the DKSH variant cache from the run (`tools/deko3d_variant_cache.py --generic
  --list <the SD's pipeline_list.bin> --runtime-log <the run's log> --merge <the SD's deko3d_shaders.bin>`, pgr3-nx's /
  katamari-nx's recipe): 3,519 variants, 18.1 MB, 0 failed (`out/variant_cache/deko3d_shaders.bin`).
- `src/renut_app.h`: an `update` folder beside the NRO / exe is the update data root when none is given (PGR4 opens
  `UPDATE:\Pgr4TitleUpdate.bin`), as `game_root` is the game's.

## Movies and music: the code (2026-12-04)

- **The movies' player**: pgr3-nx's Bink H.265 hook (`app/src/cpu/pgr4_bink_hevc.cpp`, credit pgr3-nx, kameo-nx,
  blur-nx, rr6-nx, culdcept-nx) at PGR4's addresses: the video decode `sub_829FE458` (127 instructions, `stw r11,20(r31)`
  and the four plane decodes `sub_829FC558` where PGR3's are), its caller `sub_829F7798` (to stay out of any bulk
  machine copy). Keys `pgr4_hevc_*` (`pgr4_hevc_nvdec = false` for Ryujinx, which has no H.265 NVDEC).
- From pgr3-nx's SDK, not in the base copy this tree started from: the movie file's id kept across its opens
  (`sfd_hevc.cpp`: PGR3's menus' movies went wrong on a second visit) and the XMA decoder's crash fix (`xma_context.cpp`,
  `rex/audio/xma/context.h`: FFmpeg's frame released right after its samples are copied, the packet buffer one byte
  larger; twice in about 55 PGR3 console runs).
- The base already plays Ogg Opus stand-ins of XMP songs (`sdk/src/audio/wma_player.cpp`, pgr3-nx's).
- Tools: `tools/pgr4_movies_hevc.py` (pgr3-nx's; `tools/bik_hevc_pack.py`, out/zxcb_pack.exe) and
  `tools/pgr4_music_opus.py`. PGR4 has 13 movies (404 MB; the intro 181 MB) and 115 songs (611 MB, Music0 and Music1).
- Left for step 7 (pgr3-nx's, not in the base copy): `input_right_stick_throttle`, the overlapped reads completed in
  the background (`pgr3_io_async_min_kb`), the PGO training's stick options.

**The variant cache checked** (ryu2, 600 s, the cache on the emulator's SD): 0 draws waited for a run-time uam variant
(179 in ryu1), 21 compiled in the background or ahead; the race 18.4 fps in the emulator against 10-11 (the waits were
most of it). `tools/switch/nxvideo/nxvideo.c`: pgr3-nx's `keep_driver` (the nvtegra driver's static reference freed
while a second movie held it: heap corruption, seen as rare XMA-worker crashes in PGR3), not in the base copy.

## Movies and music: the files (2026-12-04)

- `tools/pgr4_movies_hevc.py D:\projectgothamracing4\game D:\projectgothamracing4\media\movies_hevc --jobs 2`: 13 movies,
  423.5 -> 186.4 MB; 12 H.265 (the intro 181.0 -> 66.8 MB, mean PSNR 41.8 dB, worst sampled frame 35.1 dB; the
  others' means 40.1-51.0 dB), `Welcome_Career.bik` kept Bink (its H.265 91 % of the Bink video).
- `tools/pgr4_music_opus.py ... media/music_opus96`: 115 songs, 640.2 -> 376.7 MB at 96 kbit/s.
- A test folder of hard links, `D:\projectgothamracing4\game_media` (no extra disk): every game file, the 127 stand-ins in
  place of their originals (game data: never committed or shared).
- The `.baf` banks (155, 175.7 MB; the biggest `UIMusicBank.baf` 16.9 MB): Blur's format, for the web installer's
  `.xmop` (blur-nx-installer's `lib/xmop.js`; the base plays `.xmop`).

## The renderer's checks (2026-12-04, the prompt's step 3)

- **The device layout**: "delta layout guard: 32 clean looks ... retired for this run" in Ryujinx (ryu2) and 1,024
  in the PC race: the constants are where d3d.h puts them.
- **The argument registers** (`tools/arg_regs_compare.py`, the 351 Katamari / PGR4 hook pairs): 351 the same, 0
  different.
- **The calling convention**: `tools/cc_entry_census.py`: "pointer-reached functions reading v0 or v32-v63 on entry
  (must be none): none". `tools/cc_exit_census.py`: 10,500 indirect call sites, 72 with an EXIT_DEAD read after the
  call, all r0; `tools/cc_exit_reads.py`: one form, the unconditional trap `twi 31,r0,22` (131 reads): value-independent,
  as PGR3's. The liveness ABI options stay as the base has them.
- **The controller** (banjo_late_input, on): "late input: the first controller read of a frame delayed 0.0-0.5 ms on
  average" with every frame counted (PC race1, Ryujinx ryu2), the game at its speed: it reads on the swapping thread,
  as PGR3. Stays on.
- **SMAA**: "SMAA ... 0 frames" until the final composite was listed. The race draw log (`banjo_renut_diag_draw_log_s =
  200`, out/pc_runs/drawlog1, frames 5992-5993, 4,750 draws each): ... the scene, a depth and colour resolve, the HUD's
  3D parts, a 64x64 luminance chain, a 1x1 adaptation, a 320x180 / 160x128 / 80x45 bloom chain, then **pixel shader
  `DFF1E0F0383C494B`, one full-screen rectangle to 1280x720 a frame, the composite**, then the HUD's quads.
  `banjo_renut_smaa_after_ps = "DFF1E0F0383C494B"` (pgr4_switch_defaults.toml).
- **A hook added after the code generation needs `tools/direct_calls.py --redo`** (post_codegen's last pass): the
  generator's direct-call pass had made Bink's frame function call `__imp__sub_829FE458` directly, past the new H.265
  hook, so a tagged stand-in frame went to Bink's own decoder and faulted in its plane decode (`sub_829FAB78` from
  `sub_829FC558`, Ryujinx ryu3 at 25 s). `--redo`: "936 hooked addresses respected", one file changed, the call now
  through `sub_829FE458`. (gw.xex's tree has no direct-call pass: every call there goes through its hook.)

## The enhancements' log-decided keys and the audio (2026-12-04, the prompt's step 5)

- The four keys (pgr4_switch_defaults.toml, gameplay windows of the PC race race1 and Ryujinx's ryu2):
  `sasrt_gpu_skip_inert_draws` false (13-53 a window in the menus and loads, 0 in every race window of both runs);
  `banjo_renut_stream_redeem` stays true (16 lines in the PC race, from its start); `ultimate_renut_replay_inherit_same`
  false and `banjo_renut_tags_check` 256 (PGR4 replays no recorded D3D command buffers: "0 replayed" in every window,
  the two lines never print). `switch_perf_count_calls` false.
- The audio channels (`audio_channel_census = true`, PC race, out/pc_runs/audio6): FL, FR, C, RL and RR carry sound in
  every frame, LFE none (speaker config 00010001). With `audio_speaker_config = 1` (analog stereo, audio2): the same
  five channels. **PGR4 ignores the setting**, as PGR3 did: patching its mixer to stereo (blur-nx's
  tools/stereo_mix.py) is worth it only when the console's CPU table has audio near its top (PGR3's mixer was its top):
  waiting for a console profile.

**Checked in Ryujinx (ryu4, 600 s, the emulator's game folder pointed at game_media, put back after;
`pgr4_hevc_nvdec = false`, Ryujinx has no H.265 NVDEC):** MS_Games (265 frames), DolbySting (180) and the intro (5,492)
opened from their H.265 stand-ins and decoded on the CPU, every frame's tag found (form 0: Bink has byte-swapped the
packet, as PGR3's), the first frame 391 ms in the emulator; no frame failed. The radio from the Opus stand-ins
("Disturbed-Stricken.wma: Ogg Opus, 2 channels, pre-skip 312", 247 s decoded), the menus and the race as in ryu1.

## The machine copies (2026-12-04, the prompt's step 6)

- The profile: Ryujinx with the shipped settings and `switch_profile_stacks = true` (`out/ryu_profile.toml`, ryuprof1,
  720 s: the menus and the street race driven to lap 2; SMAA on, 125 frames a window; the usual errors only). Ryujinx
  samples the emulated ARM code, so it ranks the same functions a console would, not their cost there.
- `tools/switch_hot_bulk.py out/emu_runs/ryuprof1/rex_profile.log app/out/switch/renut --min-samples 1 --merge --write
  app/src/cpu/hot/localized_bulk.txt`: **496 functions** (146 under 40 instructions and 50 tiny leaves left out, as the
  guide's rule). `# out: 829F7798`: Bink's frame function (its direct call would skip the H.265 hook), as pgr3-nx's
  `824F3188`. Bink's plane decode `829FC558` is in (it calls no hook).
- **Two traps met.** (1) post_codegen on an already processed tree: since base port 469 its last step
  (`tools/tail_calls.py`) leaves `REX_MUSTTAIL return sub_X(ctx, base);`, and a second run's `localize_native.py` inlined
  that into `REX_MUSTTAIL return { ... }` (128 sites in 23 copies; neither build compiled). The fix: the generator again
  (`tools/codegen.ps1`), then post_codegen once: 496 copies in 12 shards, 0 such sites. (2) The PC build re-runs the
  generator and post_codegen when its stamp is stale (a hand-run codegen makes it so): run beside the Switch build, it
  could not write `renut_pch.h` (open in the Switch compiler) and left the tree half raw. The Switch build was stopped;
  the PC build alone regenerated it, then the Switch build alone. Both in the base hand-off (out/pgr4-for-base.md 4b).
- **The check.** `tools/run_pc_verify.ps1`'s keys (banjo_cpu_verify, the guard on every call) took PGR4 to 3 game frames
  in 311 s (verify1: 0 differences in 676 M calls, but only 166 copies reached, the menus never passed). Without
  banjo_cpu_verify and with the Ryujinx guard's sampling (`banjo_hot_guard_calls = 4000`, `banjo_hot_guard_period =
  64`; out/pc_runs/guard1, 380 s, the race driven): **465 of 496 copies reached, 9.4 M calls compared, 1 difference**:
  `sub_822FDFE0` stored one byte 0x7F where the generated original stores 0xFF (3 passes in a row), the NaN-sign class
  the porting prompt names (pgr3-nx's two such copies: x86's default NaN is negative, the Xenon's and the A57's
  positive); the guard turned it off on the PC. On the Switch both forms make the positive NaN the Xenon makes, so it
  stays in this build; pgr3-nx marked its two `off` (`822FDFE0 off ...` in the list and a fresh generation would do the
  same here). A plain run (plainhot1, 90 s, the default guard of 64 calls a thread): 360 reached, 34,716 compared, 0
  differences, 29.5 fps.
- Ryujinx (ryuhot1, the new NRO with the copies in place and the shipped settings): the race as before, the usual
  errors only, no fault.

**Geometry Wars on the Switch build (Ryujinx, ryugw1, 240 s):** a `relaunch_title.txt` naming gw.xex on the emulator's SD
(what PGR4's loader leaves before the homebrew loader's next load, which Ryujinx cannot do): "[pgr4] starting Geometry
Wars: Waves (gw.xex) (relaunch_title.txt: 'gw.xex')", the file removed, the title, the waves, the glow and game over at
59 fps, no error. The relaunch itself is the console's test.

## The console package (2026-12-04 14:31)

`tools/package_switch.ps1 -Name pgr4_rc1`: `D:\projectgothamracing4\builds\2026-12-04_1431_pgr4_rc1` (the NRO 64.3 MB with the
496 machine copies in place, md5 d69508f5324d28bd2c609490d51a7dfc, commit 0dd342b3; its ELF; the source snapshot; the
tomls with pgr4.toml the play settings; the DKSH cache of the Ryujinx runs, 18.6 MB; README.txt, PACKAGE_NOTES.txt).

## The sound banks and the packed game folder (2026-12-04; the user: "LZ4 everything")

- **The movies' ZXC pass had failed silently**: `out/zxcb_pack.exe` needs `libc++.dll` (devkitPro's clang64 runtime),
  which pgr3-nx's runs had on PATH; `tools/pgr4_movies_hevc.py` then kept every movie as NAME.bik.hevc. Packed again
  with `C:/devkitPro/msys2/clang64/bin` on PATH: the 12 movies 186.4 -> 183.3 MB (H.265 hardly compresses).
- **The .baf sound banks** (155, 175.7 MB; 5,034 WAVE chunks: 4,516 XMA at 48 kHz, 503 PCM, 5 + 5 XMA at 30 / 22.05
  kHz): the web installer's `lib/baf.js` (Bizarre Creations' bank format, blur-nx-installer's reader for a bank that is
  a whole file) for its `lib/xmop.js`; game.json's audio: 128 / 64 kbit/s, sound ids `0x50 << 24 | bank << 16 | sound`.
  The port's own set (the installer's `test/xmop_node.mjs`, ffmpeg's libopus): 136 banks as NAME.baf.xmop, 19 kept (18
  with no XMA sound the port plays from Opus, 1 not smaller), 175.7 -> 123.0 MB; `test/xmop_check.mjs` OK on all 136.
  Ryujinx (ryubanks1, game_media): 12 banks opened as .xmop, 40 sounds played from Opus ("sound 50860000 from Opus (2 ch,
  48000 Hz ...)"), no error. The PC has no libopus-0.dll here (none downloaded): there they would be silent.
- **The packed folder** (`tools/pgr4_pack_game.py`, pgr3-nx's with the banks): `D:\projectgothamracing4\game_packed`, the
  movies' and songs' stand-ins, the banks' stand-ins LZ4-packed (NAME.baf.xmop.lz4b), default.xex / gw.xex and their
  .xexp as they are, 391 files under 64 KB as they are, `Welcome_Career.bik` (kept Bink) plain, every other file
  LZ4-packed (HC 9, 256 KB blocks) whether it saves or not: 512 files 5,049.9 -> 4,908.1 MB. **The folder: 6.19 GB ->
  5.49 GB** (700 MB smaller). The web installer packs the same way (game.json's lz4 `.*`, the banks' `min_saving` 0).

## Anti-aliasing, upscaling and uam's half precision (2026-12-11)

The console's GPU time a frame in handheld mode (renut_gpu_profile's labels, the start line of Tokyo's Time Attack).

- **The menu**: "Handheld anti-aliasing" / "Docked anti-aliasing" (renut_aa_handheld / _docked: Off, SMAA, FXAA) and
  "Upscale" (banjo_renut_upscale_filter: Nearest 3, Bilinear 0, FSR Full 2, FSR Lite 5). FXAA (render/fxaa.cpp, shaders/host/fxaa.hlsli)
  is the published FXAA 3.11 console form written here (green as luma; two GatherGreen and an early exit). FSR 1 is
  AMD's (shaders/host/ffx, MIT): EASU into a texture at the display's size, RCAS into the UI target.
- **uam patch 15, packed half precision** (app/thirdparty/uam/PATCHES.md): GLSL's dk_h2op (HADD2 / HMUL2 / HFMA2 /
  HSET2 on two halves in a uint, the encodings from Ryujinx's decoder), and a PACK whose gathers uam turns into TLD4S.F16.
  The 51 host shaders compiled byte-identical before and after. The game's own shaders cannot use it and stay
  pixel-identical: the 360 computes in 32-bit floats, and halves round differently (every pair of 8-bit inputs: a * b
  1.6 % of results a level off, (a + b) / 2 22 %; only a copy exact).
- **FSR 1's deko3d forms are hand-written** (shaders/host/fsr_easu_ps.deko3d.glsl, fsr_rcas_ps.deko3d.glsl; the tool's
  --glsl): bound source textures, EASU's taps two at a time in packed halves, its gathers as halves, a tap's rotated
  offset one add from its neighbour's, the clamp as a free saturate. 612p to 720p: EASU 4.97 -> 3.34 ms (the rearranged
  f32 form) -> 2.52 (half precision); FSR 6.13 -> 3.84 ms (RCAS 1.3). The flat test on the four nearest taps' R, G and B
  (bounds EASU's difference from the bilinear sample by the threshold in each channel) costs 0.11 ms over green alone.
  A NumPy emulation against AMD's f32 FsrEasuF: 74 dB, 0.024 levels on average.
- **Bound textures for the host shaders** (tools/deko3d_host_shader.py --bound, render/bound_textures.h): SMAA's three
  passes and FXAA read the push's textures as bound ones (uam's TEXS / TLD4S, no moves into a register quad): 15-18 %
  fewer instructions, the same samples. SMAA's time hardly moved (2.74 -> 2.72 ms at 720p): it is bound by memory, not
  arithmetic. The game's shaders were bound already (1,004 shaders, all 5,436 texture calls).
- **A full-screen pass costs about 0.7 ms at 720p whatever it does**: the bilinear upscale 0.69 ms, nearest 0.69, the
  2D engine's blit 0.67 (through record::BlitScaled: e163 called plume with the proxy list and the game closed), a copy
  as a draw 0.73. So the upscale cannot be halved, and a pass removed is worth more than a shader tuned.
- **FXAA at 720p**: copied first then in place 2.12 ms (renut_fxaa_copy 1), with a depth mask 2.02 (2), into the UI
  target with the HUD sent there, no copy at all, 1.76 (3, the default; 1.64 at threshold 0.166). SMAA 2.72: FXAA 65 %.
- **Folding the AA into the upscale was slower** (renut_fxaa_fused, renut_smaa_fused, off): every output pixel redoes the
  AA of its 2x2 footprint's edge texels, ~5.5 times each at 612p to 720p. FXAA 4.23 ms against 1.80 (FXAA 1.22 + the
  upscale 0.58); SMAA 2.91 against 2.57, though its edge pass without the colour copy was 0.12 ms cheaper.
- **MSAA 2x adds 5.1 ms** (resolves +1.8, depth resolves 1.2, the scene's draws about +2); 4x measured as 2x.
- **Masks and depth-tested passes did not pay** (e174; off): FXAA in two passes (renut_fxaa_copy 4: the copy with the
  edges marked in a D16 mask, then the edge path where marked) 1.19 + 1.21 = 2.40 ms against one pass's 1.76; FSR 1 in
  three (renut_fsr_masked: a flat pass writing the bilinear sample and a two-level mask, then EASU and RCAS where
  marked) 2.00 + 1.71 + 1.37 = 5.07 ms against 2.61 + 1.30 = 3.92: a mask pass costs nearly what the pass it spares
  did, and RCAS did not get cheaper where masked. Fewer loads did not pay either (e177; reverted): FXAA and RCAS with
  a 2x2 quad's texels shared through the warp's shuffle (ARB_shader_ballot's readInvocationARB, SHFL; one gather a
  pixel where FXAA had two, three loads where RCAS had five) were slower, FXAA 1.77 -> 2.18 ms and RCAS 1.30 -> 1.66:
  the shuffles and their moves cost more than the loads they saved. FSR at the same image stays about 3.9 ms.
- **FSR Lite** (the user: "In the menu give option for FSR Full which is current implementation and FSR Lite which
  will lack RCAS"; banjo_renut_upscale_filter 5): EASU alone, drawn straight into the UI target (no EASU texture, no
  RCAS pass). 612p to 720p: 2.64 ms against FSR Full's 3.92 (e180); a little softer, no sharpening.
- **MSAA 2x's resolves and clears, each** (e174, sasrt_gpu_diag_profile_vs + _resolve_split; 1x -> 2x, ms a frame):
  the scene's colour (RGBA16F, resolved in two strips 0-480 and 480-720 by the 2D engine) 0.63 drawn at 1x -> 0.91,
  about the bandwidth of reading 14.7 MB and writing 7.4; the depth resolve's draw 0.36 -> 0.80 and its barriers
  0.10 -> 0.40 (plume decompresses the compressed depth before the shader reads it); depth clears 0.29 -> 0.83
  (they scale with the samples: no fast clear); the reflection cube (six 256x256 faces, each resolved and cleared)
  0.31 -> 0.79 (at 2x into a staging image and copied into the face by the copy engine); the clears after the
  resolves 0.10 -> 0.39.
- **MSAA: the cube faces straight into their layer** (pgr4_ms_layer_resolve, on; plume::Deko3DResolveLayer, the
  record op kD3ResolveLayer): the same dkCmdBufResolveImage through a view of the face, no staging image and copy.
  The cube's resolves and clears at 2x 0.79 -> 0.36 ms (e175). Tried and dropped: the scene's colour resolve drawn
  by a shader instead of the 2D engine, 0.914 -> 0.889 ms (it moves 22 MB a frame either way; not worth proving the
  2D engine's rounding); depth compression off (banjo_deko3d_depth_compression false: lossless, so the same image),
  which spares the 0.41 ms decompression before the depth resolve but doubles the depth clears (0.83 -> 1.76 ms):
  1.46 ms a frame worse.
- **The console runs** (the scratchpad's lb_run4.sh): nav_fast.py polls the screen (reference crops of each menu's
  heading) and presses + from the launch until the title (the movies skipped): START RACE in about 105 s instead of
  5 min. renut_diag_bench_cycle takes settings in turn at the GPU profile's reports (aa:, up:, msaa:, fu:, su:), so one
  boot measures several; the first report of each phase is left out (frames in flight).

## Frame generation (LSFG) and the frame cap's steps (2026-12-11)

The user: "please add this" (blacklight_reswitch's LSFG), "this will be another option in the user menu through button
combination", "make sure you can change the frame cap in increments of 5 from 30 to 60 please in the user menu".

- **Where it comes from**: lsfg-deko3d (PalindromicBreadLoaf, GPL-3.0-or-later; its runtime subset, as
  blacklight_reswitch carries it from Cemu-nx 1.3.3) in `app/thirdparty/lsfg-deko3d`, and blacklight_reswitch's
  `lsfg_present.cpp` (after celosia-nx's FrameGen) in `app/src/renut_engine/gpu/backend`, its keys named `pgr4_lsfg_*`
  and its files under `sdmc:/switch/pgr4-nx/lsfg`. CMake builds both for deko3d (`PGR4_LSFG`). THIRD_PARTY_NOTICES.md
  credits them.
- **How it works**: with `pgr4_lsfg_mode` on, the present draws Renut's picture (the same scan-out and overlays) into an
  image of its own instead of a swap image; the stage (or the render thread) hands it to lsfg_present, which blits it
  into the generator's history, runs the compute chain, and a present thread with a queue of its own shows the
  generated frame, then the real one. Modes: 1 = 30 x2 (60 shown), 2 = 25 x2, 3 = 20 x2; 0 off (the default). It
  runs only when the frame cap is 40 fps or more, or Off (the user: "both conditions must be met"; "Game" is PGR4's
  own 30, so none), and pauses while the game menu is open (`g_pgr4_game_menu_open`). `pgr4_lsfg_performance`: the light network (true) or
  the full one.
- **The menu** (L + R + the menu buttons): "Frame generation (LSFG)" (30 x2 / 25 x2 / 20 x2 / Off) and "LSFG quality"
  (Performance / Quality), in the twelve languages. The frame cap row: Game, 30, 35, 40, 45, 50, 55, 60, Off
  (katamari_keys.cpp's limiter paces any rate; 35-55 land on the 60 Hz display's refreshes a little unevenly).
- **The shader cache** is Lossless Scaling's shaders, from the player's own Lossless.dll: never in this repository,
  never distributed. `tools/lsfg_prepare.mjs` runs blacklight_reswitch's preparer (its installer's
  `lsfgprep-bundle.js`) in an empty Node VM context and writes `Performance/` and `Quality/` (26 shaders each:
  165 KB and 362 KB; 2 s and 19 s). Without the cache LSFG logs "[lsfg] unavailable" and shows the real frames only.
- **Where the cache lives** (the user, through the base's session: "me and naga want to make sdmc:config/lsfg/ the
  default folder so you dont need multiple copies for ports / emus", "Tell pgr4 to do the same please"; the base's port
  732): `pgr4_lsfg_folder` (default `sdmc:/config/lsfg`, read at start): the cache is read from
  `<folder>/Cache/Deko3D/{Performance,Quality}` first (Cemu-nx's layout, the user and naga: its `Cache/Drako3D` holds the
  Switch 2 shaders, which the loader cannot tell apart; the DLL itself at `sdmc:/config/lsfg/Lossless.dll`), then from
  `sdmc:/switch/pgr4-nx/lsfg/Cache/{Performance,Quality}` (where it was); the log
  says "[lsfg] shader cache from ..." for the one read; "" = this port's folder only. The dumps stay in
  `sdmc:/switch/pgr4-nx/lsfgdump`.

## The audio threads' hand natives (2026-12-08, the user: "15 hand-written natives for the CPU core that is busiest with audio work")

Branch `natives-audio`. The evidence is the console race of build e50 (`out/console_logs/bench/cmp_e50_b`, reports
26-52: 270 s of racing, stock clocks, handheld; `out/elf/renut_e50.elf`, `out/elf/renut_e50.map`).

**Where the audio runs.** Core 3 is the system core: its audio is host code only (the XMA decoder with Opus,
`XMA Decoder` 26.6 % of a core; the audio out thread 2.3 %; `Audio Worker c0` 2.2 %, 82 % host). The game's own audio
is two guest threads that float over cores 0-2 (mask 0x7, no preferred core):

| Thread | CPU | Busy samples | What |
|---|---|---|---|
| XT@827FF688 | 74.6 % of a core | 2873 | the game's software mixer: voices, the effect stage, the buses |
| XT@8291DA20 | 32.7 % of a core | 1694 | XAudio's render thread: the submix callbacks, XAudio's reverb |

Together 107 % of a core, 4567 samples: "the audio core" is that core's worth of time, spread over 0-2.

**Naming the samples inside the copies.** The ELF has no line tables for the hot shards, and a copy inlines its
callees, so a copy's symbol hides which guest function its samples are in. The shards were compiled again (in the
scratchpad, one at a time) with the build's own flags plus `-g1` (`-g` does not change the code: every copy checked
had the same instructions, 641 to 13,954 of them, as the e50 ELF's), and each sampled pc was named by the innermost
`n_<ADDR>.h` line of `addr2line -i` and the guest function and label that line belongs to. Shards 2, 3, 4, 5, 6, 9 and
10 were done (8290FFA8's copy alone).

**The natives** (`app/src/cpu/hot/pgr4_hand_audio.h`; hand.txt lines with the evidence; a localized.txt line for each
that was on the bulk list, so it keeps a hook and copy of its own). Samples are the function's own, in the race window:

| Guest function | What | Samples (of its thread; of the audio threads' 4567) | The cost removed | From |
|---|---|---|---|---|
| `sub_8280B878` | the mixer's biquad (effect type 9 of the effect stage `sub_827E45A8`) | 476 (16.6 % of XT@827FF688; 10.4 %) | the two clamps' fsel tests as integer tests of the double's bits on the recurrence's critical path; a float compare (the flush mode is proven off there) | new |
| `sub_8280DBD8` | an XAudio submix effect: front gains, side differences, four mean-square rings, a width ramp | 113 (6.7 % of XT@8291DA20; 2.5 %) | the accumulators read back from guest memory right after each store, the ring slot and gains read again per sample | new (the cost of pgr3-nx's level meter `sub_8239AA98`, written exact) |
| `sub_827E35D0` | clears r4 KB of channel blocks | 61 (2.1 % of XT@827FF688; 1.3 %) | the block address and number stored to and reloaded from the stack around each pair of DC ZVA | the 2026-12-04 native `n_8280F230`'s loop |
| `sub_827E3D10` | a 1 KB gain ramp | 18 (0.6 %; 0.4 %) | eight index doublewords stored to the stack every pass | blur-nx's `n_822E48F8` (the same ramp, another build) |
| `sub_8280C500` | a 1 KB block's finite / range check | 13 (0.5 %; 0.3 %; 322 in the profiles of the bulk list) | each sample converted, stored as a doubleword, read back as a halfword, loaded again | new |
| `sub_828D8C78` | the C runtime's `_finite` of a double (a member of eight copies) | 7 in `n_8280E918` | the halfword read of the doubleword just stored | new |

Together 688 samples, 15 % of the audio threads' time. Keys (`PGR4/Enhancements`, on by default, read once):
`pgr4_hand_biquad`, `pgr4_hand_xaudio_upmix`, `pgr4_hand_zero_kblocks`, `pgr4_hand_gain_ramp`, `pgr4_hand_block_check`,
`pgr4_hand_finite`. The copies' own keys `banjo_cpu_native_sub_<ADDR>` are not read in the in-place NRO; the
`pgr4_hand_*` keys are, so they are what an A/B flips. Also on the branch: localized.txt lines for two natives of
2026-12-04 that the bulk list had dropped, `sub_82929768` (34 samples on XT@8291DA20) and `sub_8280F230` (27 on
XT@827FF688), which ran as generated code in this race.

**How each was checked.** Exact, as the guide asks: each native is the copy's statements with only the measured cost
changed, writes back every register its copy writes back (hand.txt `exact=`), stores the same bytes (stack words and
store cards included: the cards through a page-by-page form of the copies' rule, `pgr4a::CardV`, since
`::banjo::hot::Card` clears every page's card for a range over two pages), and declines (before writing) every input it
does not handle exactly. Not having the console or Ryujinx, each was compared on the PC host with the copy's own
statements: a test file includes the copy header (`app/generated/hot/n_<ADDR>.h`, or the member form in a caller's
header) and the natives, compiles them together for x86-64 (MSYS2 GCC 16, the copies' defines, `-ffp-contract=off`),
puts random inputs in a 4 GB guest space with the image dump at 0x82000000 (ordinary values, denormals, infinities,
NaNs, buffers in a viewed range so the cards matter, every card set), runs the copy, puts everything back, runs the
native, and compares guest memory (cards included) and the registers:

| Native | Random calls | Declined | Differences |
|---|---|---|---|
| `n_8280B878` | 15,000 | 2,977 (parameters changed, a NaN coefficient, 64+ channels) | 0 |
| `n_8280DBD8` | 6,000 | 284 (a NaN gain, a slot outside its ring) | 0 |
| `n_827E35D0` | 400 | 0 | 0 |
| `n_827E3D10` | 3,000 | 0 | 0 |
| `n_8280C500` | 4,000 | 0 | 0 |
| `n_828D8C78` | 20,000 | 0 | 0 |

And each compiles for the Switch with the shards' own flags (the branch's build); the biquad's loop there is fsub,
fcmpe, fcsel where the copy has fcvt, fmov, cmp, ccmp, cset, cmp, fcsel.

Two findings of that check went into the natives: `::banjo::hot::Card` clears non-view cards that the copies leave set
(now `CardV`), and with a NaN gain or coefficient the copy and a native can keep different NaNs of two NaN operands
(the compiler orders a commutative operation's operands as it likes), so those inputs decline. The NaN payload of two
NaN *samples* meeting in one operation is the same open class as the copies' own against the Xenon.

**Set aside**, by the guide's gate (condition 5, "a cost a rewrite removes"):

| Function | Samples | Why not |
|---|---|---|
| `sub_8290FFA8`, XAudio's reverb (1,448 instructions) | 993 (58.6 % of XT@8291DA20) | flat over its delay lines' loads (cache misses: "hand code does not remove them") |
| its members `8290F690` `8290F458` `8290F960` `8290F100` `8290F528` `8290E938` `8290EFD0` `8290F7F8` | 11-50 each | the same delay-line loads and stores |
| `sub_826A4970`, a fill by 128-byte lines | about 166 inside six voice copies | the time is the DC ZVA pairs themselves (the samples sit right after them); a native's memset clears the same way |
| the voice and node bodies `827FC828` `827FD768` `827EB728` `827EC6E0` `827F8E10` `827E87F8` `827E5CD0` `827E59D0` `827E45A8` | 17-212 own each | dispatch over node types, object fields (cache misses), indirect and real calls; their peak loops' fsel tests are the codegen's (below) |
| `sub_827E3F30`, the crossfade (blur-nx's `n_8230CBB8`) | about 30 | the copy is already that native's form (one tbl a vector, fmla, cards by runs): flat |
| `sub_82912960`, XAudio's ramped mix | 86 | memory: 17 of its 68 loop samples on one load, 16 on the dcbt prefetches |
| `sub_827E3660` / `827E3770`, vector scales | 13 / 1 | straight-line arithmetic and memory |
| the effects `8280AA48` `8280ADD8` `8280CA88` | 41 / 54 / 34 | flat over their arithmetic |
| `sub_8280E918`, `8291C1A0`, `8291D180` | 52 / 40 / 29 | indirect and kernel calls; 8280E918's own loop is the fmadds chain its result needs |
| `sub_826A4B88`, XMemCpy | about 45 | a candidate (a dcbzl loop with two counters in the stack), left for its size: 17 registers written back over five paths |
| `sub_82818178`, int16 to float (blur-nx's `n_822D92D8`) | 30 | the copy already merges the lvlx / lvrx pairs; its shard was not mapped to show a removable cost |
| `sub_82816A40`, a 5 KB clear | 31 | the stack reloads of 827E35D0, but it calls `sub_8280F1C8` (a 1 KB copy loop) first: a native would need that call |
| `828000F8`, `8280D3D0` and the voices' bus mixes | 47 / 59 | their samples are in the 2026-12-04 natives (1 KB add, multiply-add, copy) already |

**For the main session.**
- The fsel test (`rex::ppc::GeZeroAnyMode`: fcvt, fmov to a general register, two compares, cset) is 1,867 sites in
  the generated tree. Wherever the codegen already proves the flush mode off (`REX_FLUSH_KNOWN_OFF`) a float compare
  (`x >= 0.0`) has the same truth table; a codegen pass doing that would take the biquad native's gain to every voice's
  peak loop (827EB728, 827EC6E0, 827F8E10, 827E87F8: 10-12 sites each) without hand natives.
- The 28 earlier hand natives (2026-12-04) have no localized.txt line, so the bulk list dropped their copies
  (localize_native.py's warning): `sub_82929768` (34 samples on XT@8291DA20) and `sub_8280F230` (27 on XT@827FF688)
  ran as generated code in this race. A localized.txt line each would give them back a copy and a hook.
- The branch changes hand.txt and localized.txt: the generated tree has to be made again (`tools/codegen.ps1`, then
  `tools/post_codegen.py` once: 1 and 31 minutes here) before a build of it.
- A trap met on the way: a guest address anywhere in a source outside `app/src/cpu/hot`, a string included (the first
  key descriptions said "(sub_827E35D0)"), makes `localize_native.py` and `direct_calls.py` take the function for an
  app hook: its copies then call it as a real call ("an app hook may replace it") and its native is placed nowhere.
  The key descriptions name no address now.

## The audio natives, round 2 (2026-12-08, the user: "another 15", reusing the other ports' natives where they match)

Branch `natives-audio-2` (on `natives-audio`). The same evidence: the e50 console race (`cmp_e50_b`, reports 26-52,
`out/elf/renut_e50.elf`). Samples inside the copies were named by guest function the first round's way, one copy at a
time: the copy header from the main checkout's generated tree of 2026-12-04 (the tree e50 was built from) compiled
alone with the shards' flags plus `-g1`, its instructions aligned with the ELF's symbol (89-100 % alike), each sampled
pc named by the innermost `n_<ADDR>.h` line.

**The ranking** (the two audio threads' 4567 samples, a function's own samples, its inlined copies included; the
first round's natives in it for reference):

| Guest function | Samples | What | Here |
|---|---|---|---|
| `sub_8290FFA8` and its members | 1045 | XAudio's reverb (`princeton_digital::stereo_room_t<float>::process`) | **native** (banjo-nx's) |
| `sub_8280B878` | 476 | the mixer's biquad | round 1 |
| `sub_827FC828` `827EC6E0` `827EB728` `827E59D0` `827E5CD0` `827FD768` `827F8E10` `827E87F8` `827E6878` | 26-212 | voice and node bodies | set aside (below) |
| `sub_826A4970` | 168 | fill by 128-byte lines | set aside (round 1) |
| `sub_82912960` | 86 | XAudio's ramped channel mix | **native** (banjo-nx's) |
| `sub_827E35D0`, `sub_8280DBD8`, `sub_827E3D10`, `sub_8280C500` | 13-113 | | round 1 |
| `sub_8280D3D0`, `sub_828000F8` | 59 / 47 | 45 / 47 of them inside the 2026-12-04 natives `n_827E3878` / `n_827E3AC0` | done |
| `sub_8280ADD8`, `sub_8280AA48`, `sub_828092D0`, `sub_828173B8` | 46 / 40 / 26 / 16 | effects, a vector filter | set aside |
| `sub_826A4B88` | 44 (and more on other threads) | XMemCpy | **native** |
| `sub_8280E918`, `sub_8291C1A0`, `sub_8291D180` | 43 / 36 / 24 | | set aside (round 1) |
| `sub_827E3F30` | 30 | crossfade | set aside (round 1) |
| `sub_82818178` | 30 | int16 to float | **native** (blur-nx's design) |
| `sub_8281BF38`, `sub_828D92F0` | 25 / 18 | a voice update and the C runtime's `pow` it calls | set aside |
| `sub_82816A40` | 31 | a 5 KB clear after `sub_8280F1C8` | set aside |
| `sub_82805FC0`, `sub_828135B0`, `sub_82831CD0`, `sub_828137F0`, `sub_82803D88`, `sub_8282E788`, `sub_82821360` | 13-22 | voice and stream updates | set aside |

**The natives** (keys in `PGR4/Enhancements`, on by default, read once; code in `app/src/cpu/hot/pgr4_hand_reverb.h`
and `pgr4_hand_audio2.h`; a hand.txt line with the evidence and a localized.txt line each):

| Guest function | What | Samples | The cost removed | From | Key |
|---|---|---|---|---|---|
| `sub_8290FFA8` | XAudio's reverb with its ten members | 1045 (61.7 % of XT@8291DA20, 20 % of a core) | the late network's per-sample chain through guest memory: each sample reloads every section's write index, output and coefficients from the room and ~65 pointers from the frame and stores them back (byte-reversed, a card test each); here the state stays in registers, the network runs a section at a time over the 256 samples (no two-tap line feeds back inside a block for the game's delays), every other stage 4 samples a step | banjo-nx's `banjo_reverb_native.cpp` (the same XDK reverb), ported | `pgr4_hand_reverb` |
| `sub_82912960` | XAudio's ramped channel mix | 86 (5.1 %) | a guard note and a store-card test on every 16-byte store (26 samples on the stores) | banjo-nx's `n_rex_XAudioMixFrameBufferChannel` | `pgr4_hand_ramp_mix` |
| `sub_826A4B88` | XMemCpy | about 45 on the audio threads, inlined in many other copies | per-16-byte card tests, the unaligned path's byte reversals, the dcbzl loop's counter through the stack | new (the memcpy natives' contract) | `pgr4_hand_xmemcpy` |
| `sub_82818178` | int16 PCM to float | 30 | the eight vector stores of each 32-sample pass, each a guard note and a card test; the merged-load checks | blur-nx's `n_822D92D8` (the same routine) | `pgr4_hand_pcm16` |

**The reverb port.** banjo-nx's native is the same library routine (the same ten member calls in the same order, the
same room offsets) but another compile of it, so three things differ in this build and were found by the check below:
the occlusion filter's loop is unrolled 4x here and fuses `a * s1` at position 0 (banjo-nx's: 8x, the other product);
the late network's two outputs add their taps the other way round (`(rmix + y19b) + y13b`, `(lmix + y26b) + y6b`); and
every fmadds here is one single-precision fused operation (`FmaddsSingleKnown`), where banjo-nx's build rounded through
double. banjo-nx also left its 18,000-byte frame alone; this build's 17,872-byte frame is written as the copy leaves
it: every stage works on an image of the guest frame (so its buffers alias as the guest's do, some at `(r1 + k) & ~127`),
and the image goes back whole with the copy's pointer spills, the late loop's counters and its spills of sample 255,
and the two members' red-zone words (the crossfade length's fctidz at frame - 128 and - 112). The output mix is the
copy's own vector operations on the written-back buffers, which also gives the copy's v1-v4.
Declines: a non-finite input sample or a NaN gain or coefficient, and every later call on a room that has seen one (a
table of tainted rooms: the copy has then put NaNs into its lines, and which of two NaNs survives an operation depends
on operand order); write indices outside their lines; ranges over the physical view's edge, inputs or outputs over
the room or the frame, a frame in pages whose cards Renut reads. vivapinata-nx and the base carry the same banjo-nx
file (vivapinata-nx with its own addresses, never reached there); this is its first verified port to another build.

**How each was checked.** As the first round: the copy's own statements (the worktree's generated tree, the same
bytes as e50's for these copies) and the native compiled into one x86-64 test (MSYS2 GCC 16, the copies' defines,
`-ffp-contract=off`), random inputs in a 4 GB guest space with the image at 0x82000000, buffers in a viewed range
half the time (cards compared), the host's csr put back before each run; guest memory, cards, the listed registers
and the flush mode compared:

| Native | Calls | Declined | Differences |
|---|---|---|---|
| `n_8290FFA8`, random rooms (ordinary delays; small delays: the per-sample and group fallbacks) | 2,600 | 0 | 0 |
| `n_8290FFA8`, one room carried over 250-400 calls (game-like indices; seven seeds) | 1,900 | 0 | 0 |
| `n_8290FFA8`, built with hardware FMA | 50 | 0 | 0 |
| `n_8290FFA8`, non-finite inputs | 100 | 98 | 0 |
| `n_82912960` (0-600 samples, overlapping channels, NaN and denormal samples) | 3,000 | 61 (unaligned) | 0 |
| `n_826A4B88` (0-4 KB, every alignment) | 20,000 | 1,114 (overlap, empty) | 0 |
| `n_82818178` (0-1030 samples) | 20,000 | 545 (over 1024, unaligned) | 0 |

Every path of the reverb was taken (of the 5,200 vardelay_t<16384> calls in the random rooms: crossfade 2,044, vector
copy 304, general 2,852; the late network by block in 596 calls, per sample in 2,004; the sequences add 2,109 vector
copies). Rooms with NaNs, infinities and denormals sprinkled into their state: 297 of 300 equal,
the other 4 differ only in which NaN payload survives where two different NaNs meet: the state the taint rule keeps
out (NaNs can enter a room only through declined inputs and parameters). Host timing of the reverb (a sanity check,
not evidence): 76.5 us a call for the copy, 13.3 us for the native (x86-64 with FMA). Each compiles for the Switch
with the shards' flags (the late network's loops as `fmla` on four lanes).

**Reuse search.** Searched (code only) every port under `D:` with `app/src/cpu/hot`: banjo-nx (and -ult), blur-nx (and
c1, public, base-update), pgr3-nx, katamari-nx, renut-ultimate's base, bangaio-nx, culdcept-nx, halo3-nx, hexic2 /
hexichd, ilomilo-nx, kameo-nx, keflings / worldkeflings, ketsui-nx, nights-nx, pacman-nx, the PopCap ports (bejeweled3,
blitz, feedingfrenzy 1/2, peggle 1/2, zuma, zumasrevenge), pokersmash-nx, rr6-nx, ssasr-nx, sa2-nx, sasrt-nx,
vivapinata-nx; matched by instruction shape, constants and callees:

- **Matched and reused**: banjo-nx's XAudio reverb (`stereo_room_t<float>::process`: the same call tree, room layout
  and constants; listings 45 % alike by opcode, another compile) and its ramped channel mix (the same vmaddfp ramp;
  banjo's build fixed at 256 samples, this one takes r7); blur-nx's int16-to-float `n_822D92D8` (the same routine and
  2^-15, another compile: written again for this build's bounds and frame words).
- **Matched, already here**: the C runtime's memcpy / memset / memmove (banjo-nx, sa2-nx, bangaio-nx, the PopCap and
  Rare ports: PGR4's `sub_828D7DB0`, `sub_828D8238`, `sub_828DB5F0`, `sub_826A50F0`, `sub_828D8CA0`); blur-nx's 1 KB
  add / copy / multiply-add and gain ramp (the 2026-12-04 natives and round 1); pgr3-nx's level meter (round 1's
  `sub_8280DBD8`).
- **No native anywhere**: XMemCpy (pokersmash-nx named it and set it aside; blur-nx's universal C-runtime list names it
  without a native), so its native is new.
- **Not matched / not used**: blur-nx's audio graph natives (`822BEDD0`, `8230AD50`, `822E17C8`, `822E98B0`...) and
  pgr3-nx's audio natives (`82410420`, `8239D0E0`, `823974B0`...) are inexact (those users allowed it); this branch keeps
  to exact natives. blur-nx's `82954478` (sine) and `82954F28` (an exp reduction): PGR4's hot maths is the C runtime's
  `pow` `sub_828D92F0`, another routine. banjo-nx's XAudio voice filter and sample-rate converters, blur-nx's resampler
  kernels and table lookups: PGR4's profile has no such function hot (its voices are the game's own mixer). sasrt-nx's
  audio resampler: Sega's engine.

**Set aside** (the guide's condition 5):

| Function | Samples | Why not |
|---|---|---|
| the voice and node bodies (table above) | 26-212 own | object fields at their first load (68 of `827FC828`'s on one load, 43 of `827E59D0`'s on another), dispatch over node types, real and indirect calls; their peak loops' fsel tests are round 1's codegen note |
| `sub_8280ADD8`, `sub_8280AA48`, `sub_828092D0`, `sub_828173B8` | 46 / 40 / 26 / 16 | flat over their vector / scalar arithmetic and stores (cards already by runs in `8280AA48`) |
| `sub_828D92F0` (`pow`) in `sub_8281BF38` / `sub_828201A8` | 18 | its samples are the double-precision reduction chain itself |
| `sub_82816A40` | 31 (22 in its clear) | the clear's stack reloads are removable, but its first call (`sub_8280F1C8`, a loop of `sub_827FF840`'s 1 KB copies, itself a native) would have to be done inside the native too |
| `sub_82805FC0` | 21 | a fctidz / fcfid round trip through the stack, but real and indirect calls around it |
| `sub_828135B0`, `sub_82831CD0`, `sub_828137F0`, `sub_82803D88`, `sub_8282E788`, `sub_82821360`, `sub_8291CC48`, `sub_8291D420`, `sub_829320A8`, `sub_82931B00` | 9-22 | object loads and indirect / kernel calls (spin locks) |

That leaves 4 natives of the 15 asked for: past these, no audio function's samples show a cost a rewrite removes.

**The build.** The generated tree was made again in the worktree (codegen 57 s; post_codegen: 54 files changed, the
natives placed in front of their copies: the reverb's, the mix's in `n_82912960` and `n_82912A88`, XMemCpy's in 35
copies, the converter's). The Switch build itself did not run to the end: the worktree's build folder no longer held
the SDK libraries' precompiled headers (removed after round 1 to save disk), so ninja wanted all 261 steps, and the
space guard stopped it at step 5 when D: fell to 1.84 GB free (the six headers it had made, 1.1 GB, were removed again:
D: back to 2.9 GB). A build of the branch needs about 1.5 GB more than D: has. Compile-checked instead with the build's
own flags (objects written to another drive): `banjo_hot_guest.cpp` (the four copies of localized.txt with their
natives, the keys) and hot shards 5, 8 and 11 (the copies holding XMemCpy and the router's mix as members): all exit 0.

**For the main session.** A console race of this branch's build against e50 (or the same scene): XT@8291DA20's CPU
(32.7 % of a core at e50) should fall by most of the reverb's 20 % (`pgr4_hand_reverb` off for the A/B), and
`n_82912A88`'s samples by the mix's store tests; XMemCpy's and the int16 converter's share on XT@827FF688 by their
card tests. Function-level shares need the build's ELF (the reverb's samples move into the native's symbols:
`pgr4rv::LateBlock`, `VarDelay`, `AllpassRun`...).

## The audio natives, round 3 (2026-12-08, the user: "15 more", reusing banjo-nx's XAudio natives)

Branch `natives-audio-3` (on `natives-audio-2`, 08f09e3e). The same evidence and method as round 2: the e50 console
race (`cmp_e50_b`, reports 26-52, `out/elf/renut_e50.elf`), samples named by guest function in the copies compiled
again with `-g1`, the exactness bar of the first two rounds.

**banjo-nx's XAudio natives in this build.** banjo-nx's generated tree carries the XDK's symbol names; each of its XAudio
routines was looked up among PGR4's 33,827 generated functions by the shape of its listing (opcode trigrams, then the
listings side by side: constants, callees, frame). Banjo's XDK is 2.0.7645 (banjo-nx's docs/xdk-versions.md), PGR4's
2.0.6132 (its XAUD library): where the routine exists it is another compile.

| banjo-nx | Routine | PGR4 | e50 samples | Here |
|---|---|---|---|---|
| `banjo_reverb_native.cpp` | `stereo_room_t<float>::process` | `sub_8290FFA8` | 1045 | round 2 |
| `n_rex_XAudioMixFrameBufferChannel` | the router's ramped channel mix | `sub_82912960` | 86 | round 2 |
| `n_82B6B258` (hand native) | the per-voice state-variable filter (`fnmsubs` / `fmadds` per sample) | none: no PGR4 function has its shape (best 0.15, unrelated 25-instruction functions). PGR4's voices are filtered in the game's own mixer (round 1's biquad `sub_8280B878`) | - | nothing to reuse |
| `banjo_xaudio_native.cpp` | `SRC::LinearVector::ProcessBlock<short,1>` | the SRC family at 0x82920000-0x8292FFFF (`sub_82920180` the nearest, 0.14) | 0 (`sub_82920F50`, `CResampler::Process`: 2) | nothing to reuse: the game's voices reach XAudio already mixed |
| copy `banjo_cpu_native_sub_82B0D0C0` | the limiter (log10 / log / pow a sample) | none (Banjo's game code) | - | - |
| copy `banjo_cpu_native_xaudio_router` | `CRouterEffect::Process` | `sub_82912A88` | 24 outside the mix | a spin lock (`KeRaiseIrql`, `sub_829F4A6C`), calls (`sub_82915400`, `sub_82915588`, XMemCpy, the VMX memset): no cost a rewrite removes |
| copies of `CEngine::ProcessFrame`, `CRoutedVoice::ProcessEffects`, the voice state getters | the engine's and voices' control code (`ProcessVoiceList`, `CVoice::Process`, `CVoice::ProcessEffect`, `SwapActiveLists` matched here) | `sub_8291D180`, `sub_82931B00`, `sub_829320A8`, `sub_8291D338` | 24 / 9 / 12 / 2 | spin locks, object loads, indirect calls (round 2's list); these were machine copies in banjo-nx too, not hand natives, and PGR4 has its own copies |
| - | SRC `NativeVector::Process<float,2>` | `sub_82929768` | 34 | the 2026-12-04 native (its copy back in round 1) |

So of banjo-nx's XAudio natives, round 2 took the two that run here; nothing else of its XAudio list has samples in
PGR4's race.

**The rest of the audio threads.** Every sampled line of the 46 copies mapped in round 2 was sorted by the kind of cost a
rewrite removes (a stack word stored and read back, a fctid / fcfid round trip, an fsel test, a guard note or card test
per store): past rounds 1 and 2 only `sub_82816A40` (19 such samples) and `sub_82805FC0` (9) keep one; `sub_8280ADD8`'s
13 sit on its vector stores and loads themselves. The generated functions with samples (no copy) were read too:
`sub_828057D0` (19) keeps two fsel tests on its chain. Three natives:

| Guest function | What | Samples | The cost removed | From | Key |
|---|---|---|---|---|---|
| `sub_82816A40` | a stream buffer's 1 KB copies out (`sub_8280F1C8`, `sub_827FF840`) and its 5 KB clear | 31 (its in-place symbol; 22 in the clear) | the KB address and number stored to the stack and read back beside every DC ZVA pair (round 1's `sub_827E35D0` cost); one clear and one card pass, the copies as `n_827FF840` makes them | new (round 1's clear, the 1 KB copy native's blocks) | `pgr4_hand_clear_5k` |
| `sub_82805FC0` | a voice's play position step (pitch interpolation, fctidz, the fraction's carry) | 22 (13 in the step) | the `lwz` of the stack word its `stfiwx` has just stored (6), the stores and card tests made once | new | `pgr4_hand_voice_pos` |
| `sub_828057D0` | a voice's pitch clamped to [1/256, 4] (a virtual call) | 19 (generated code: no copy before this round) | the two fsel tests (an integer test of the double's bits each) as float compares; a localized.txt line gives it a copy | new | `pgr4_hand_pitch_clamp` |

Code in `app/src/cpu/hot/pgr4_hand_audio3.h`, a hand.txt line (with the evidence) and a localized.txt line each; keys
in `PGR4/Enhancements`, on by default, read once. Declines (the copy runs): `n_82816A40` with the 1 KB copy native's key
off, unaligned blocks, the copies over their count word or the buffer word, the clear over the frame;
`n_82805FC0` on the voice's lock call (`sub_82805EB0`, a real call) and when the position reaches its end (the loop and
end callbacks, indirect calls); `n_828057D0` only on ranges over the view's edge.

**How each was checked.** As in round 2 (the copy's own statements and the native in one x86-64 test, MSYS2 GCC 16, the
copies' defines, `-ffp-contract=off`; random inputs in a 4 GB guest space with the image at 0x82000000, buffers in a
viewed range half the time; memory, cards, the listed registers, the link register and the flush mode compared). New
this round: the stack half the time in the 0x7F000000 view (whose cards Renut reads), so the stack's own card marks are
compared too. Each was checked first against the copies of the tree as it was (`sub_828057D0`'s against a copy
`tools/localize_native.py` wrote to a scratch folder), then against the copies of the regenerated tree. That second
check found that the localized.txt forms write back more registers at their return than the bulk forms did (the bulk
forms' LiveOut had dropped them): `n_82816A40` now also leaves r5 (r4 + 4), r9 (0, or `n_827FF840`'s 224) and r10 (896,
the clear's last offset), `n_82805FC0` f11 and f12 (the fraction and the parameter as loaded), f13 (1.0), r9 and r10 (the
frame counter test's 2q and 6q, q = the counter / 6), as those copies do, and hand.txt's exact= names them all.

| Native | Calls | Declined | Differences |
|---|---|---|---|
| `n_82816A40` (0-20 blocks; sums with a carry out of 32 bits; 1 in 40 the buffer word in the clear or the copies, the source over the destination; 1 in 50 unaligned) | 100,000 | 9,542 | 0 |
| `n_82805FC0` (ordinary and non-finite pitches, positions near and at the end, the lock word, every frame counter) | 100,000 | 23,226 | 0 |
| `n_828057D0` (any +44, any f1 double: NaN, infinities, denormals; the global scale changed) | 100,000 | 0 | 0 |

Mutations of each native (a stack word, a register, the carry's fraction, the stack's card, the flush mode, the
multiply's rounding) were each caught by its test.

**Set aside** (besides round 2's list, which stands):

| Function | Samples | Why not |
|---|---|---|
| `sub_8280E918` (an XAudio submix's level check) | 52 (43 own) | its check loop reloads two stack words a sample, but the function starts with an indirect call and real calls (`sub_828000F8`'s tree, `sub_82915428`), which a native cannot make |
| `sub_826A4970` (XMemSet by 128-byte lines) | 168 | checked again: the zero path is the DC ZVA pairs themselves (a native's memset clears the same way) |
| `sub_8280ADD8` (a vector effect) | 46 | its samples are on its vector stores and loads; the three vector spills are not where the time is |
| `sub_82805770` (a voice's rate) | 6 | a leaf whose cost is its divide and two conversions; its two std / lfd pairs are the kind post_codegen forwards in a copy (`/*fwd*/`, as in `n_8280E918`) |
| `sub_82915170` (XAudio's XMA context poll) | 11 | a hardware register read (the XMA decoder's host code) |
| `sub_82831158`, `sub_82815D78`, `sub_82815DD8`, `sub_82815F18` | 4-7 | calls and indirect calls; a four-instruction getter |

That leaves 3 natives of the 15 asked for.

**The build.** The generated tree was made again (codegen 43 s, post_codegen 31 min: the three natives placed in front
of their copies, `n_828057D0.h` a new copy) and the Switch NRO built with one job, no PGO, no LTO: `app/out/switch/renut.nro`
of 22:37 (108,144,659 bytes; a first attempt of 398 steps, the SDK's precompiled headers made again, stopped at
step 252 on the trap below, the second ran the 153 left; D: never under 47 GB free). It also carries round 2's natives, whose own full build had not run.

A trap met on the way: post_codegen run a second time without a fresh codegen (to take a changed hand.txt exact= list)
left the tree broken: the generator's recompiled files still held the first run's tail calls (`REX_MUSTTAIL return
sub_X(ctx, base);`), and localize_native.py copied them into its call blocks (`REX_MUSTTAIL return { ... }`, hot shard 0
failed to compile, `n_82578400.h`). codegen.ps1 alone said "up to date"; moving `app/generated/codegen.stamp` aside made it
write the 132 files again, and post_codegen on those was clean. Always codegen, then post_codegen, as the first rounds
said; with the stamp moved when nothing the generator reads has changed.

**For the main session.** On the console these three are small next to round 2's reverb: together 72 of the audio
threads' 4567 e50 samples (1.6 %), of which the rewrite can take perhaps half. An A/B of a race against round 2's
build: `pgr4_hand_clear_5k`, `pgr4_hand_voice_pos`, `pgr4_hand_pitch_clamp` off; the samples of `sub_82816A40` and
`sub_82805FC0` on XT@827FF688, and of `sub_828057D0` (now a copy, `n_828057D0`) where the generated function was.

## All 41 hand natives on the PC (2026-12-11, the user: "Verify all 41 on pc")

natives-audio-3 (rounds 1-3 above: 13 audio natives) merged into master, then a PC build from a fresh codegen (both
stamps moved aside: "132 written ... 0 module(s) up to date"; -j 2, each machine-copy shard's clang++ 7.7-8.7 GB) and a
guard run of it.

**PC-only build breaks** (the PC had not been built since 12-05; the Switch's work since then compiled only there):
- render/draw.cpp, the cube faces' layer resolve (`record::ResolveLayer`, plume's Deko3DResolveLayer): deko3d only; the
  PC keeps the staging image and the copy.
- The card groups: on Windows the runtime holding `rex_card_groups` is a DLL, which neither the machine copies' card
  marks (renut_pch.h, banjo_hot_prelude.h) nor draw.cpp name through an import. banjo_hot_prelude.h now declares the
  array itself (as renut_pch.h does); off the Switch draw.cpp defines the game's own copy, written by those marks and
  read by nothing: `CardGroupsOn` is false off the Switch (as the base's port 655), since the runtime's own writers zero
  the DLL's copy.
- draw.cpp's `RegisterGroups` (and `kNibblePairGroups`) sat inside the deko3d-only pushed-buffers block, but
  `LiteralRunsOf` uses it in every build: moved out. The base's draw.cpp has the same layout (for its next PC build).

**The run** (out/pc_runs/guard41, 480 s; tally.txt there): `banjo_hot_guard_calls = 4000`, `banjo_hot_guard_period =
64`, `banjo_hot_bulk_lines = true` (a line per reached copy with its own compare count); 12-05's input script into the
St Petersburg race, then the throttle held from 240 s to 440 s with a steer every 40 s (the 300 s capture: lap 1 of 4,
0:53). 6408 copies reached, 12.4 M calls compared. The log rotates near 5 MB (guard41.1.log holds the start): a tally
reads both. Per native: the copies that hold it (their headers' "Hand-written natives in front of their copies"), the
compared calls of those reached, and any difference in them.
- 40 of the 41 natives' kinds reached ("hand-written native of ...: ON").
- 36 compared with no difference in any copy holding them, the 13 audio natives among them (the pitch clamp 649,623
  calls compared, the voice position step 573,566, the int16-to-float 55,998, the 5 KB clear 23,793, the reverb 6,730,
  the upmix 5,334; the gain ramp and the 1 KB clears 3.39 M through their holders).
- 4 reached but only compared up to the first call the guard cannot repeat (their holders always make one; the stores
  before it matched): the six-plane test 822C2278 (in sub_823B26C8), the table refresh 823C64A0 (sub_823D67A0), the
  one-pole audio filter 82817EA0 (sub_828387A8), the ramped mix 82912960 (its own copy not reached: only through the
  router copy sub_82912A88; the host harness had compared it).
- 1 not reached: the tree iterator 828CCA40 (not on 12-05 either).
- Copies the guard switched off: 12-05's four and sub_822FDFE0, all one kind (byte +12 of a 64-byte write, 0x7f
  against 0xff: a NaN's sign), none holding a hand native; stores-before-the-stop differences only in sub_82301F90 and
  sub_822E9C08 (as on 12-05, the same kind).

## The base's codegen batch, and a console-trained PGO+LTO build (2026-12-12, the user: "can you train on console so we can get a PGO+LTO build", then "yeah please port in the codegen improvements")

**What came over** (base commits 45db253fb, b9d65089e and d1a47406d, from the base's hand-over note for pgr4; pgr4 had
the base's ports 1-550 only):
- The game-code ideas of ports 663-669 and 709 (the card mark inline; ideas 98, 142 and 127 off), port 670 (a plain
  dcbz clears its whole 128-byte line), and the pipeline ports 671, 672, 683, 687 (renut_pack.h's NEON 2-10-10-10
  pack), 690/691 (the function table's relocation and the module link: nothing to do here), 692 (the module passes
  after codegen) and 701 (the PGO dump thread a libnx thread).
- tools/localize_native.py, tools/store_cards.py, banjo_hot_common.h and banjo_hot_prelude.h as the base's (pgr4 had
  not changed them, or the base's hold pgr4's changes), and the new banjo_hot_card_runs.h and tools/gen_card_runs.py.
- Kept as pgr4's own: the data lists (hot_edges, hot_functions, indirect_promotions, localized, localized_bulk;
  indirect_no_cache.txt an empty header, not Katamari's), tools/switch/pin_plan.py and the PGR4_PIN_HOT_CODE block.
- Left out: ports 673-682, 684-686, 689 and 693-708 (the render thread, deko3d, display sync, threading and kernel
  files; 704-708 are pgr4's own hand-off 4 under the base's names, which would have made second copies), and port
  688's branch thunks and linker script.
- New options in app/CMakeLists.txt, as the base sets them: RENUT_SNAN_PASS, RENUT_LOOKUP_BASE_RELATIVE,
  RENUT_GOT_FREE_GLOBALS, RENUT_DISPATCH_CHECK_ROUNDED, RENUT_CARD_RANGE_ONE_COMPARE, RENUT_CARD_GROUP_INDEXED,
  RENUT_GEN_CARD_RUNS, RENUT_CARD_RUN_COMPARE, RENUT_HAND_CARD_RUNS, RENUT_GUEST_CAS_FIXED, RENUT_GUEST_FENCES_FIXED,
  RENUT_FLOAT_BE_REG_FORM, RENUT_SINGLE_STORES_VECTOR, RENUT_DOUBLE_STORES_VECTOR, RENUT_HOT_ROOT_INLINE and
  RENUT_HOT_COPIES_TEXT_HOT on; RENUT_CARD_MARK_OUTLINE off.

**New for PGR4 in it:** tools/inline_memcalls.py finds the C runtime's memcpy and memset by their first 14
instructions (the base's game-code idea 59). PGR4's are 828D7DB0 and 828D8CA0 (the hand natives' word copy and byte
fill), which the old defaults (N&B's addresses) missed: 618 of 1206 memcpy calls and 211 of 507 memset calls have a
constant size of 1-256 bytes and are now inline in the generated functions.

**Tests:** the batch's tool tests pass but for two parts that check Katamari's data: switch_hot_bulk_pgo_test (no PGO
rows in the bulk list) and localize_batch1_test's ideas 110 and 115 (Katamari's D3DResource_Release sub_824DB5C8 and
KickOff_hook sub_824E0298).

**PC checks** (a fresh codegen, "132 written"; -j 2; 0 errors):
- out/pc_runs/guardsync2: 12-11's guard keys and input script, 480 s, the same St Petersburg race. 6019 copies
  reached, 8.13 M calls compared; 34 of the 41 natives compared with no difference in any copy holding them.
- The guard switched off five copies that hold the byte fill 828D8CA0 (sub_8231BCA8, sub_8252C678, sub_827D69E0,
  sub_8280E3D0, sub_8288BA58), each for r6 alone. Their originals now inline a constant-size memset (48, 60, 52, 256
  and 216 bytes), and that form leaves r4-r6 as they were: volatile registers that no caller reads. The copies' hand
  native sets r6 past the last word, as the routine itself does. Not a wrong result. The guard compares r6 because the
  copy writes it (for the base: idea 59's inline forms leave the routines' volatile registers; a copy calling a hand
  native of the same routine is flagged).
- The int16-to-float 82818178: 55,998 calls compared on 12-11 in its own copy; now its callers' copies
  (sub_82806450, sub_828387A8) take it in, and the guard compares neither (each makes a call it cannot repeat). The
  native's code is as on 12-11.
- sub_822FDFE0: a NaN's sign (0x7f against 0xff), as on 12-11.
- The first run (out/pc_runs/guardsync) gave the script's file name for `--input_script`, which takes the script
  itself: attract mode only.
- out/pc_runs/poisonsync (`banjo_hot_poison_dead = true`, the guard at 1 call in 1048576): the picture right through
  laps 2-4 of the race, no crash, no NaN; only the same r6 lines.

**The instrumented build crashed on the console, and why (an SDK bug, fixed here).** The first instrumented PGO+LTO
NRO (221 MB) closed while loading, twice: an unhandled guest read in sub_826A4F50 (the game's large memcpy under its
XMemCpy, sub_826A5000), at a different address each time. The plain synced NRO (135 MB) and a PGO-use + LTO NRO of the
synced code with the 12-06 profile (145 MB) ran the menus and a Tokyo race without it. The faulting load added the
copy's source (the context's r4 + 0x2B0) to w16, and in both runs w16 was the NRO's base + 0xA2D8174: the address of
`__libnx_exception_entry`. crt0 jumps to that entry with a plain `b` (128 MB of range); at 163 MB into the instrumented
binary the linker put a veneer in between (`adrp x16 / add x16 / br x16`), so every exception arrived with x16
already overwritten, the dump kept that value and the resume (resume_ctx.h) gave it back. A handled fault (the copy's
dcbz128 on a watched physical page) therefore returned to the copy with x16 wrong; GCC had kept the offset 0x30 in
x16 across it. The plain build's entry is at 38 MB and the PGO-use build's at 100 MB: no veneer, but the latter is
close. Fix (sdk/src/core/exception_handler_switch.cpp): the entry's assembly in section
.text.unlikely.rex_exception_entry, a group libnx's switch.ld and tools/switch/pgr4_switch.ld put right after crt0
(main, in .text.startup just behind it, sits at 10-33 MB in these builds), and svcReturnFromException as an inline
`svc 0x28` (a `bl` to it could need a veneer of its own). Not .crt0 itself, tried first: crt0 comes from libnx.a, after
the game's objects, so a .crt0 of ours went in front of it (_start at 0x374, the entry at 0: an NRO that would not
start; caught with nm before the console). Check a build with `nm -n renut`: _start at 0, no
`____libnx_exception_entry_veneer`. The plain build with it (entry at 0.5 MB) ran the menus and the St Petersburg race on
the console. For the base: every port's SDK has this entry.

**Training (12-12, the user: "Make sure to train on the track that has the high draw count 4000+").** Not Tokyo Time
Attack this time (alone on the track: 2,300-3,400 draws a frame) but the St Petersburg street race (Palace Square,
with opponents and crowds: ~3,700-4,100 draws a frame on the console). Route, mapped on the console and scripted in
out/pgo_tools/nav_stpete.py (nav_fast.py's launch and driver steps first): Single Player, Arcade Mode, chapter 1
"Catch Me If You Can", Event 1 (Street Race, St Petersburg, 4 laps), the default Ford Sierra Cosworth RS500, Steel; the
race starts by itself. tools/pgr4_drive_minimap.py laps it (the Sierra, 4th of 8). One session: launch, menus, the whole
race (300 s of driving, 4 laps), HOME: banjo_pgo_1.stream, 19.5 MB, merged alone (tools/pgo_merge.py ... pgo-inplace
--gen-build): 564 .gcda files. The 12-06 profile is kept in out/pgo_tools/pgo-inplace_1206.

**A profile change needs a new build folder (or a clean one).** ninja does not see the .gcda files as inputs: the
use folder built at 09:33 with the 12-06 profile went straight to its link after the merge, with every object still
compiled against the old profile. Stopped; the use build of the new profile is in app/out/switch-pgo-use2.

**St Petersburg on the console, per-draw cost** (out/pgo_tools/race_metrics.py: the 10 s windows with 3,000+ draws a
frame; render-thread busy time over the windows' draws):
| Build | Draws a frame | Render thread, ms a frame | us a draw | GPU, ms a frame |
|---|---|---|---|---|
| the user's NRO (12-06 PGO+LTO, before the sync) | 3,675 | 12.66 | 3.445 | 12.44 |
| plain, synced, with the entry fix (12-12 11:07) | 4,027 | 14.81 | 3.677 | 13.24 |
| instrumented (training) | 3,735 | 29.11 | 7.794 | 13.47 |

**The PGO+LTO build (12-12 13:51).** app/out/switch-pgo-use2/renut.nro (142.9 MB; a copy in
out/pgo_tools/renut_pgolto_stpete_1212_1351.nro): the synced code, the exception-entry fix, BANJO_PGO=use with the St
Petersburg profile, full LTO (14 LTRANS jobs; the link 30 min), in place, no guard forms, the hot-code pin off (as
the instrumented build it was trained with). No coverage-mismatch line in its log; nm: _start at 0, the exception
entry at 0.5 MB, no veneer. Not yet run on the console: the user moved the work to another computer first. Its check
there: out/pgo_tools/nav_stpete.py, tools/pgr4_drive_minimap.py for the race, then out/pgo_tools/race_metrics.py
against the plain synced NRO (out/pgo_tools/renut_plainfix_1212_1107.nro) and the user's 12-06 NRO, as in the table
above. (Run the same day after all: below.)

**The comparison (12-12 16:38-17:02, the user: "Go ahead").** out/pgo_tools/cmp_run.sh, one run each on the console,
the same script and driver: nav_stpete.py to the St Petersburg grid, 240 s of tools/pgr4_drive_minimap.py (the whole
race; every run finished 4th), HOME, closed; race_metrics.py over the 10 s windows with 3,000+ draws a frame. Logs in
out/pgo_train_1212/cmp.
| Build | Windows | Draws a frame | Render thread, ms a frame | us a draw (per window: mean, sd) | GPU, ms | fps |
|---|---|---|---|---|---|---|
| the user's (12-06 PGO+LTO, before the sync) | 20 | 3,707 | 15.03 | 4.056 (4.08, 0.27) | 12.92 | 30.0 |
| plain, synced, entry fix (12-12 11:07) | 18 | 3,795 | 15.17 | 3.996 (4.02, 0.24) | 12.73 | 30.0 |
| **PGO+LTO, St Petersburg profile (12-12 13:51)** | 19 | 3,737 | **10.23** | **2.738 (2.76, 0.21)** | 12.99 | 30.0 |
The new build's render thread: -32 % a draw against the user's build, -31 % against the plain synced one; its slowest
window (3.23) beat the fastest of either (3.49, 3.52). The plain synced build, without PGO or LTO, now costs what the
12-06 PGO+LTO build did. The earlier table's rows came from shorter drives with menu windows in them: use this one.

## Building on the fast PC (2026-12-12, the user: "push the sources to the fast PC over SSH and build there this please")

`ssh fastpc` (alias in ~/.ssh/config; the remote shell is cmd.exe; no D: drive there, the project at
C:\projectgothamracing4\pgr4-nx; devkitPro, Python 3.14, VS Build Tools 18 installed). Pushes go one at a time over
the Wi-Fi and builds are announced to the other sessions ("fastpc push start/done", "fastpc build start/done"); two LTO
links at once do not fit its 31 GB.

**What the Switch build needs there** (first time, 12-12; ~2 GB pushed in 6 min):
1. The sources: `tar -C /d -cf - --exclude=projectgothamracing4/pgr4-nx/app/out --exclude=projectgothamracing4/pgr4-nx/out
   projectgothamracing4/pgr4-nx | ssh fastpc "tar -xf - -C C:/"` (make C:\projectgothamracing4 first: its tar does not
   create a missing top folder). The .git comes along.
2. Inputs the configure reads from the excluded folders: out/deko3d_tools, out/glslang, out/renut_shader_dump (58 MB),
   app/out/renut_switch and app/out/renut_switch_release (7 MB, from a PC build: tools/renut_switch_shader_cache.py).
3. Their deko3d_glsl_switch.cpp and shader_cache_switch.cpp embed `.incbin "D:/projectgothamracing4/..."`: send copies
   with D:/ rewritten to C:/ (both folders), or the compile fails with "file not found: D:/...".

**Build:** C:\projectgothamracing4\fastpc_tools\fastpc_build.bat FOLDER [JOBS1] [JOBS2] (copy in
out/pgo_tools/fastpc_build.bat; CMAKE_EXTRA for PGO/LTO options; the log beside it): configure (every time: a failed
configure leaves a cache behind), every object but the hot shards at JOBS1 (14), then the hot shards (7-9 GB each) and
the link at JOBS2 (3). Run it over ssh in the background with `-o ServerAliveInterval=30`. The plain Switch build took
28 min there (15:07-15:35) against about 1 h 50 min here; its NRO matches this PC's (135.1 MB; _start at 0, the
exception entry at 0x79648 in both). Bring an NRO back for a console run from here with `scp
fastpc:C:/projectgothamracing4/pgr4-nx/app/out/FOLDER/renut.nro <local>`.

**LTO links there need make in PATH** (C:\devkitPro\msys2\usr\bin, at its end; fastpc_build.bat does it): GCC runs an
-flto=14 link's LTRANS pieces in parallel only through make. Without it the instrumented build's 510 pieces went one by
one (296 in 68 min); with it, 14 at once. PGO builds there are made at C:\, instrumented and use alike (see "Why it
lost" above: a profile works only for builds at the path that recorded it).

## BOLT over PGO+LTO: tried, not kept (2026-12-12, the user: "Commit, install, then BOLT")

The base's BOLT port (docs/bolt-switch.md; in the tree since the fair test below):
rearranges the linked program from a recording of branch counts. Built, instrumented and optimised on the fast PC (BOLT
in its WSL), recorded and compared on the console.
- **Build:** PGO+LTO with the St Petersburg profile and the BOLT layout (RENUT_SWITCH_BOLT=ON: GCC's hot/cold split
  off, a code reserve after .text), app/out/switch-bolt-pgo there: 65 min the first time, later relinks ~75 s from the
  LTO cache.
- **Functions instrumented:** 1,786 generated game functions (99.99 % of the PGO profile's activity) and the whole
  renderer and graphics layer (an early tools/switch/bolt/hot_list.py). -funcs-file-no-regex needs BOLT's own names: a
  file-private function is NAME/1, so nm's names alone miss the renderer (the first pass left out FastDrawLocked);
  BOLT's "skipping processing X per user request" lines give them. 5,793 functions, 490,426 counters.
- **Recording:** one St Petersburg race (10-18 fps while counting), no pair dropped. Optimised: 3,745 functions with a
  profile, 2,157 laid out again, taken branches -52.7 % by BOLT's count. The NRO that ships, reserve sized: 168 MB.
- **The console ABBA** (A the installed PGO+LTO build, B BOLT; one whole race each, the same driver; handheld at
  stock clocks, CPU 1020 MHz, GPU 460.8 MHz, on battery; out/pgo_tools/abba_run.sh, logs in out/pgo_train_1212/cmp):
  | Run | Draws a frame | Render thread, us a draw (per window: sd) | ms a frame | GPU, ms | fps |
  |---|---|---|---|---|---|
  | 1 A | 3,965 | 5.16 (0.44) | 20.4 | 28.3 | 29.4 |
  | 2 B | 3,877 | 5.64 (0.44) | 21.7 | 27.8 | 29.4 |
  | 3 B | 3,836 | 5.67 (0.42) | 21.6 | 27.8 | 29.3 |
  | 4 A | 4,115 | 5.28 (0.42) | 21.5 | 28.9 | 29.2 |
  BOLT: 8 % slower on the render thread (both B runs above both A runs). Not kept then ("BOLT, the fair test" below).
- **Why it lost (the user: "why was bolt slower could you do a little investigation"): an unfair test, not BOLT.** The
  sampled profiles (out/pgo_tools/prof_diff.py) showed B's render thread inlined differently, and the control (the BOLT
  layout build without BOLT) cost 8.81 us a draw: BOLT took it to 5.6. The fast PC's PGO use build had lost the profile
  of every file-private function: GCC identifies a function that is not public by its source file's path (and line and
  name), the profile was recorded by a build at D:/, the fast PC compiles at C:/, and -Wno-missing-profile keeps it
  quiet. With -Wmissing-profile, render/draw.cpp there: 595 functions "not found in profile data", FastDrawLocked
  among them (public functions, the recompiled game's, kept theirs). So: record and use a profile with builds at the
  same path (both on the fast PC, or both here), and check a use build's draw.cpp with -Wmissing-profile. (subst D: was
  no way round it there: D: is a Windows install stick.)
- **At stock clocks the GPU is the limit here:** ~28 ms a frame in this race against a 33.3 ms frame, the render thread
  ~21 ms. The afternoon's comparison ran about twice as fast on both (its clocks were not logged): compare per-draw
  costs only between runs at the same clocks (rex_profile.log, "clocks:").

## The base's latest fixes, and the second PGO round (2026-12-12 evening, the user: "could you please get the latest fixes from the ultimate base")

**Taken** (the base at 4aded479; tools/ult_port_sync.py, then out/pgo_tools/pick_merge.py and resolve_1212.py for the
conflicts): 717 (the system keyboard froze the game), 718 (no swap chain rebuild for a window notice), 719, 720 (one
barrier before a scaled resolve's level copies), 721, 722, 724-727 (physical heaps under one lock, task handles, longest
path match, suspend tokens), 739 (r1 in copies after a second post_codegen run; PGR4's tree had none of it), 740 (FSR /
upscaler shaders made whichever pass is first), 741 (frame caps 35-55 at their own rate), 742 and 750 (LSFG: the
limiter holds the real frames; room for 512 compute jobs), 743 (provisional pipelines kept 250 ms), 744 (no heap walk
every 5 min), 747 and 748 (tools, SDK guards), tools/switch_remote.py refusing unknown button names.
**Left out:** 732/733 (PGR4's own form already), 737 (BOLT), 745, 746, 751, 752 (options, off), 748's XDK tables.
**Not looked at yet:** the base's ports 551-662 and 673-708 that are not PGR4's own.

**Tests:** fnv_v11_ports, rexglue_014_ports, localize_tailcall_r1 and peer_round_1212 pass (trimmed to what is here).
Built for the Switch only (plain, instrumented, use); **no PC build of it yet**.

**The second PGO round, whole on the fast PC** (instrumented switch-pgo-genC, use switch-pgo-useC, both at C:\, so
the profile keeps the private functions: render/draw.cpp with -Wmissing-profile, 0 not found): one St Petersburg race
(Arcade event 1, 4 laps). pgo-inplace/ is now this profile (the D:\ one of the morning in git 84538d0d and
out/pgo_tools/pgo-inplace_1212_D). With make in PATH the use build took 21 min, all in.

**On the console** (23:13-23:32, charging: CPU 2397 MHz, GPU 1228.8 MHz): the new build against the morning's, one race
each, 10.34 ms a frame at 3,663 draws against 10.50 at 4,070; at the same draws +0.07 ms (+-0.19) on the render thread,
-0.23 ms (+-0.18) on the GPU: the same speed. frame_cap = "40": 40.0 fps in the race. Installed (pgr4-nx.nro; the
morning's is pgr4-nx_pgolto_stpete_1212_1351.nro.bak). LSFG's fix is not tested on the console.
**XMA decoder:** off core 3 (banjo_system_core_xma = false) took the app's share of core 3 from 31 to 14 %, but the
frame rate from 29.2-29.5 to 28.5 and left 2 audio requests without data in a race: put back at the user's word.

## BOLT, the fair test: 5 % off the render thread, installed (2026-12-13, the user: "then run the fair BOLT test")

The same chain as above on a fully profiled build: the BOLT-layout PGO+LTO build made on the fast PC at C:\ with the
profile recorded there (app/out/switch-bolt-pgo2; draw.cpp with -Wmissing-profile: 0 missing; 24 min with make in
PATH). The list script (now tools/switch/bolt/hot_list.py) writes BOLT's names for private functions (NAME/1 to /4) and adds the copies' out-of-line
callees (banjo::hot, banjo::hand: 13,294, 1.2 MB): 19,267 functions instrumented, 508,604 counters, 3.5 min in WSL.
One St Petersburg race recorded; the input relinked at 32 MB and no data reserve (BOLT used 22.4); optimised: 1,940
functions laid out again, taken branches -19.2 % (a full profile leaves BOLT less to do than the half one: -52.7 %).

Six console races, A C B B C A (out/pgo_tools/race_seq.sh; A the installed PGO+LTO build, C the BOLT layout without
BOLT, B BOLT), every one at CPU 2397 MHz and GPU 1228.8 MHz (charging), 30.0 fps:
| Race | Build | Draws a frame | Render thread, ms | us a draw | GPU, ms |
|---|---|---|---|---|---|
| 1 | A | 3,768 | 10.63 | 2.82 | 12.95 |
| 2 | C | 3,944 | 11.12 | 2.82 | 13.29 |
| 3 | B | 3,697 | 10.00 | 2.70 | 12.96 |
| 4 | B | 3,802 | 10.13 | 2.66 | 13.06 |
| 5 | C | 3,724 | 10.49 | 2.82 | 12.92 |
| 6 | A | 3,747 | 10.64 | 2.84 | 13.05 |
At 3,800 draws: the layout alone +0.05 ms (+-0.13); BOLT -0.56 ms (+-0.13, -5.2 %) against the installed build, -0.62
(+-0.10, -5.7 %) against its control. The game's main thread, its audio thread and the GPU unchanged; no new errors.
Installed: pgr4-nx.nro = BOLT (176.5 MB; out/pgo_tools/renut_bolt3_stpete.nro); the PGO+LTO build before it is
pgr4-nx_pgolto_fixes_1212.nro.bak. The BOLT support is in the tree since 2026-12-13 (the user: "Commit"; base port 737, RENUT_SWITCH_BOLT, OFF unless
asked for), the function list as tools/switch/bolt/hot_list.py. A BOLT release needs one more step after PGO:
instrument, record a race, optimise (docs/bolt-switch.md, "The run").

The game threads' CPU in the same races (rex_profile.log, % of a core at 30 fps; A / C / B): main 32.9 / 33.3 / 33.1,
audio 35.6 / 35.8 / 36.6, two races of one build up to 1.3 apart: no gain to see. The base measured the same on
Katamari and why: after PGO most taken branches left in game code are loops' jumps back, which no layout removes.

## The base at a9b58d998, new code generation, the memory predictor, and a PGO+LTO build of it all (2026-12-13/14)

The user: "update to the latest commit do new codegen try the predictor and no longer do pgo lto or bolt atm", "come up with
some more rules please", then "do isnstrumented run and then pgo+lto build pls".

**Taken:** the base's 4aded479..a9b58d998 (ports 753, 755-757; out/pgo_tools/sync_1213.py, one three-way merge a file; two small
conflicts). Left out: natives/ (the library and its finder), tools/with_drive.py, the base's docs but docs/memory-predictor.md,
and Katamari's two rule lists. A fresh `rexglue codegen --ignore-stamp` with the rebuilt generator, then post_codegen.py once.
Port 755's steps in PGR4: 12,779 dot products in 400 functions merged, 1,541 + 11,975 unaligned vector loads as one load or
one word, 3,453 text and copy loops eight bytes at a time, 395 + 10 interlocked loops as one pair of exclusives, the hand
natives' live registers for 41 natives.

**PC check** (guard run, the race driven for 200 s): 14.96 M calls compared, 6,034 copies reached, 34 of 41 natives
without a difference. The differences: the five known ones in r6 (an inline memset leaves it), and a NaN's sign in the unused
fourth word of vectors (sub_822FDFE0 as before, eleven more car-physics functions through the merged dot products).

**The predictor** (docs/memory-predictor.md). Recorder 12 fps, the race clock at real time; three places of a driven St
Petersburg race. PGR4's threads wait for memory 21 % of their time in the model (main thread 26, audio 31), Katamari's main
thread 43. Two additions of ours, in the base since port 763: the rule kind `rel` (a word that is added to a base: the audio
graph's inputs) and prefetch_tune.py --earlier N (which earlier access lies at a constant distance from a miss).
| On the recording the search did not see | Rules | All | Audio thread | Main thread |
|---|---|---|---|---|
| the base's kinds | 35 | -3.3 % | -8.5 % | -2.6 % |
| + rel | 51 | -4.3 % | -11.5 % | -3.1 % |
| + --earlier 250 | 100 | -5.4 % | -13.9 % | -4.9 % |
app/src/cpu/hot/prefetch_ahead.txt holds the 100 rules (80 places; two addresses have no plain load), silent_stores.txt 14
stores that change nothing (10 of them made conditional).

**Console, plain builds** (St Petersburg, 240 s; charging, CPU 2397, GPU 1228.8, memory 2733 MHz; ms of CPU a frame at
30 fps, each race; out/pgo_tools/race_seq.sh, race_threads.py, race_fit.py):
| Thread | Before | New codegen | + 100 rules |
|---|---|---|---|
| Main XThread | 13.19 13.17 | 12.56 12.73 12.33 (-4.8 %) | 12.46 12.15 (-6.7 %) |
| XT@827FF688 (audio) | 12.51 12.38 | 11.95 11.92 11.69 (-4.8 %) | 11.26 11.06 (-10.3 %) |
| XT@824038D8 | 3.19 3.24 | 3.18 3.42 3.05 | 3.06 2.92 (-6.9 %) |
| all threads | 52.9 53.4 | 52.3 52.6 51.2 (-2.1 %) | 51.3 50.9 (-3.9 %) |
Render thread at 3,800 draws and GPU unchanged; no look-ahead faulted but the self-test; no thread slower by more than its
races differ, so every rule stayed. By function (a hint only) the gains are where the best rules are: sub_827FC828,
sub_827FD768, sub_823B3020.

**PGO+LTO** (whole cycle on the fast PC at C:\projectgothamracing4\pgr4-nx: switch-pgo-genP, one driven race on the console, 18.1 MB,
565 .gcda files, switch-pgo-useP in 19 min; tools/pgo_profile_check.py: 1,525 functions of three sources, 0 missing).
pgo-inplace/ is that profile. No BOLT. Against the installed build (PGO+LTO+BOLT of the old code), order new old old new:
| Thread | Installed | New | |
|---|---|---|---|
| XT@827FF688 (audio) | 12.39 12.79 | 10.89 10.94 | -13.3 % |
| Main XThread | 10.79 10.80 | 10.44 10.43 | -3.3 % |
| XT@824038D8 | 3.60 3.57 | 3.13 3.06 | -13.6 % |
| renut render | 9.16 9.20 | 9.16 9.21 | +0.1 % |
| all threads | 46.9 47.9 | 44.1 44.2 | -6.8 % |
At 3,800 draws the render thread is +0.33 ms (+-0.19) against the BOLT build and -0.57 against the same PGO+LTO without BOLT
of 12-12; the GPU is the same (13.0 ms). The NRO is 129.5 MB (the installed one 176.5).

**Open: the PC build hangs while driving.** After two to three minutes of real driving a car's wheel position is a NaN and the
push-out loop of sub_822E9A18 (a wheel out of the scenery, until nothing touches) never ends. Seen with the copies off at
12 fps (the recorder) and on at 27 fps (the guard run), and in the PC build of 12-12 with the copies off, so it is older than
this update. Every race on the console so far ran to its end. input_live_file (PC only, with
input_script) lets another program hold the pad: out/pgo_tools/drive_pc.py drives the PC game by its minimap with it.

## Release 1.0.0 (2026-12-14)

**Settings** (app/pgr4_switch_defaults.toml, built into the NRO, and app/pgr4_switch.toml, the settings file it writes; the game
menu's reset gives the same): 720 lines handheld, 900 docked, 2x MSAA in both, no SMAA or FXAA, the game's own 30 fps,
log_level off (only logs/rex/rex_crash.log and rex_assert.log are written, at a crash). Also built in now, as the test
console had them in its pgr4.toml: the XMA decoder on core 3, the stream cache at 384 MB, kernel_handle_lookup_striped,
masseffect_io_ranges_mb 512.

**Build:** PGO (pgo-inplace/, the race of 12-14) and LTO, `-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON -DSASRT_HOT_IN_PLACE=ON
-DSASRT_HOT_GUARD_FORMS=OFF -DPGR4_PIN_HOT_CODE=OFF -DBANJO_RENUT_RELEASE_SHADERS=ON`: no game shader inside; the
installer makes deko3d_glsl.bin and the shader cache from the player's copy.

**Shader coverage.** The base's predictor (deko3d_predict_pipelines.py) alone caught 4 to 7 % of what the rest of the list
asked for. tools/deko3d_variant_cross.py crosses each shader's recorded draws with the states it was seen with elsewhere.
Trained on the first 75 % of the console's pipeline list (4,768 records):
| Minimum score | Variants | Of all the list asks for | Of what came later |
|---|---|---|---|
| 0.2 | 8,330 | 97.2 % | 54 % |
| 0.0908 | 17,895 | 98.1 % | 69 % |
The release's levels are made from the whole list: 8,780 and 18,742 variants.

## Motion blur setting (2026-12-17, the user, asked whether PGR4 should get PGR3's: "Yes, add it")

PGR4's motion blur is one full-screen pixel shader, `9C1A27C28C3DB0E2`, drawn once a frame over the resolved scene and its
depth, before the HUD's 3D parts (PC draw log `out/pc_runs/drawlog_mb`: the draw after the two 1280x720 resolves, vertex
shader `38D08AC51498648C`). A pixel whose alpha is 1 or more gets its motion from the depth and constants 154-159 and
takes, in a loop of three steps, two samples a step along it (one for each scale of constant 159), each weighted by the
mark in its alpha; the result is their mean with the pixel itself. The other pixels (the car) take their four neighbours.

- **Setting:** `pgr4_motion_blur` (0 High: the game's 6 samples, 1 Low: 3 of them, the scales in turn, 2 Off: none), the
  game menu's Motion blur row under the anti-aliasing rows (`src/pgr4_menu_rows.h`, 12 languages; set by `renut_app.h`
  through `SetGameMenuRows`), applied at once. After pgr3-nx's `pgr3_motion_blur`.
- **How:** `tools/deko3d_glsl_opt.py` pass `mbloop` gives that shader constant 1420 (a sample not taken is `vec4(0)`: its
  mark is 0, so it weighs nothing); `render/draw.cpp` puts the level in the pipeline key (`sasrt_words[35]` bits 8-9) for
  that pixel shader, `render/pipeline.cpp` hands it over as specialisation constant 1420. In-run A/B 632: the menu's level
  in the on half, High in the off half. The Switch's renderer only.
- **Checked:** with the constant 0, uam's output for the shader is byte-identical to before; of the 1,004 shaders only
  this one changed (`app/out/renut_switch/deko3d_glsl.bin` rebuilt; the old one in `out/mb_1217/before`). Ryujinx, build
  `sw-mb1`: `emu_mb_off` (Off against High, A/B 632) and `emu_mb_low`: the variants with `1420 2u` / `1420 1u` compiled
  and drawn, no error but the usual two. Not done: the row seen on screen, a console measurement (the help text gives
  sample counts only).
- **For a release:** the web installer has its own copy of the shader tool (`pgr4-nx-installer/py`, kept in step by its
  `tools/sync_from_base.py`); without the pass the row does nothing for a package made there. The console's variant cache
  compiles the shader's new variants on first use.

## The base at 5adb06d02 (ports to 907), for 1.0.1 (2026-12-18, the user: "Sync up with the base and prepare instrumented builds for both PGR3 and PGR4 and make a final build for both bumped up by 0.0.1 with PGO+LTO when rr6 session tells you")

**What was taken, and how.** Until now each sync brought only the base's changes since the one before (a three-way merge a
file), so PGR4 never had the base's ports 551-662 (other games' fixes) and kept its own names (`pgr4_*`) for what the
base took from it under `renut_*`. This time:
- **The SDK (`sdk/`), Renut's renderer (`app/src/renut_engine/`) and the third-party code (`app/thirdparty/`: uam,
  XenosRecomp, plume) are the base's files.** Not Direct3D's hook layer, which follows a game's XDK (`gpu/d3d/hooks/`,
  `d3d.h`, `d3d_native.h`, `d3d_native_state.cpp`; tools/ult_port_sync.py's DEFAULT_HAND): those stay PGR4's (the base's are
  Katamari's; with them the game's Vd* calls went unhooked and nothing was drawn). The base did not change them since a9b58d998. A comparison of every setting's default (out/pgo_tools/cvar_defaults.py, PGR4's
  names turned into the base's) found PGR4's renderer to be the base's apart from names and A/B numbers, with four
  defaults that differ (below); PGR4's renderer changes since its last hand-off were the base's own fixes, the motion blur
  setting and the natives' A/B switches.
- **Put back on top of the base's files:** the motion blur setting (`render/draw.cpp` SasrtSpecWordsOf and the key,
  `render/pipeline.cpp` constant 1420), the natives' group switches (`banjo_renut_tuning.cpp/.h`), and PGR4's shader
  inputs in XenosRecomp: `RENUT_VERTEX_INPUT_NORMAL2`, `RENUT_VERTEX_INPUTS_POSITION5_6` (`shader_common.h`) and
  `RENUT_INTERPOLATOR_TANGENT1` (`renut_interpolators.h`) at 1 (0 in the base).
- **PGR4's own in-run A/B targets moved** (the base now uses 620-622, 630-642 and up): the SDK natives' groups 620-625 are
  670-675, the faster natives' 626-631 are 676-681, the motion blur's 632 is 682.
- **LSFG under the base's names:** `pgr4_lsfg_*` keys are `renut_lsfg_*`, `PGR4_LSFG` is `RENUT_LSFG`, the menu flag
  `g_renut_game_menu_open`; the base's LSFG GPU round (waves, direct output, the heights per console mode) comes with it.
- **The rest of the tree:** the files PGR4 never changed (161: tools, the profiler, `app/src/me`, `app/cmake`) are the
  base's; the files with PGR4's own lines (the natives, `hand.txt`, `localized*.txt`, `prefetch_ahead.txt`, `game_menu.cpp`,
  `renut_app.h`, `app/CMakeLists.txt`, `tools/deko3d_glsl_opt.py` with pass `mbloop`, `tools/localize_native.py`) took the
  base's changes since a9b58d998 by a three-way merge (out/pgo_tools/sync_1218.py). Left out: Katamari's own files (its SDK
  natives ported from PGR4, `banjo_hot_opt.inc`, `prefetch_ab.txt`, its tomls), the natives library, the docs.
- **Code generation:** the base's generator (ports 585-589's jump tables and gap fill, 769, 906's batch 8 among them),
  rebuilt here (`app/out/pcgen`, target rexglue), then a fresh generation, Geometry Wars' code and post_codegen once.
- **Settings PGR4 keeps where the base's default differs** (app/pgr4_switch_defaults.toml): `renut_immediate_packet_keys`
  and `renut_marks_learn` (PGR4's device chunk +0x2F80, written unmarked) on, `ssasr_oob_triangles` on (as 1.0.0 had it;
  off in the base since port 600), `renut_prefetch_selftest` off (1.0.0 tried the look-ahead's bad read only on request:
  Ryujinx ends the program there). `renut_handover_min_texels` is the base's 4097.
- **Shaders:** the base's cache tag is `uam110-sw8-bnx7` (port 612: every float multiply in the Xenos' rule), PGR4 had
  bnx6: a 1.0.0 shader cache is compiled again by 1.0.1. uam has patches 16-18 now (PGR3's: fetch folds, dFdy as the GPU
  takes it, the post-RA schedule). The shader package and the variant cache were made again with the new XenosRecomp and uam.
- **A base bug fixed here (sent to the base):** port 906's `tools/codegen_batch8.py` (idea 310) writes `REX_R1(l_r1.u32)` into
  the copies but defined `REX_R1` only in the pch's Switch branch, so a PC build of a regenerated tree failed. It now also
  puts `#define REX_R1(x) ((u32)(x))` in the PC's branch (the same address; the Switch's code unchanged).
- **A second base bug, a wrong result (sent to the base):** port 906's idea 359 (the vec3 load) rewrote two interleaved
  lvlx / lvrx / vor sequences into nested scopes with the same names, so the outer load read the inner one's address (PGR3's
  guarded run caught it). 12 of PGR4's copies had such nests (18 places): undone in them (out/pgo_tools/vec3_unnest.py), and
  `codegen_batch8.py` now leaves a load whose stretch overlaps a rewritten one as it was.
- **Shaders:** `tools/switch_shaders.ps1` with the new XenosRecomp (1,004 shaders; app/out/renut_switch: deko3d_glsl.bin 2.36 MB,
  the shader table from the PC build's new one, app/out/pcgen), and the variant cache from the card's pipeline list of
  12-16 (out/con_1216/card): 3,243 variants, 16.3 MB, none failed (out/sync1218_shaders/deko3d_shaders.bin).

## Release 1.0.1 (2026-12-18, the user: "now finish the PGR 4 1.0.1 release")

**What is new against 1.0.0:** the base to its port 907 (above) and its ports 945-948 (the user: "put in the MAKO and uam
commits ... don't bother with retraining"): MAKO Scaler as a choice in the game menu's Upscaling row (`banjo_renut_upscale_filter`
6; the default stays bilinear) and uam patch 19 (packed halves from TEXS / TLDS, MAKO's FP16 form; a shader that packs no
texture result is unchanged). The motion blur setting (12-17). The race music's volume (below). MAKO's notice in
THIRD_PARTY_NOTICES.md and dist/switch/LICENSES.txt (the installer's package carries the latter).

**The music volume (the user: "fix the audio slider in pgr4 like pgr3", "make sure the default volume is the same as pgr3"):**
app/src/cpu/pgr4_music_volume.cpp hooks sub_827FFBB8, the audio engine's volume for the submix the captured XMP music goes
through, and gives the volume, times `pgr4_music_volume_gain`, to the host's WMA player (WmaPlayer::SetTitleScale, as
pgr3-nx's). Only the races' music is an XMP playlist (the log's `[xmp] playing` comes at a race's start); the menus' music is
the game's own audio, mixed by the port at the game's voice volumes, so Menu Music Volume needed nothing (moved and saved in
the options it calls nothing here). On the console (rel101b, 18:47-18:51: Music Volume saved from 8 down to 2, then the St
Petersburg race): the race's music started at the old level, 0.384, and the game stepped it to the new one, one step every
2 s: 0.294, 0.216, 0.150, 0.096, 0.054, 0.024, i.e. 0.006 times the setting squared (10: 0.6). A first try (rel101, 18:14)
had looked as if the setting reached nothing: its blind menu presses had not reached the slider (its screenshot is the
Single Player menu). `pgr4_music_volume_gain` is 2.604 (1 / 0.384): Music Volume 8, the game's default, plays at the
decoder's full scale as all music did before; 9 and 10 are held there too, the lower settings, the pause and the fades keep
their shape. The game's sound engine keeps named variables as PGR3's does (`MusicVolumeIn/Out`, `UIMusicVolumeIn/Out`,
`MusicVolumeOption`, `MenuMusicVolume`; sub_826A0870, sub_8269FFE0, sub_82689B18; the profile's bytes written by
sub_825E59E8). The hook's log (info, none in a release) gives each change of 0.005 or more.

**Build:** the instrumented build of the synced tree (switch-pgo-gen1218) trained on the St Petersburg race on the console
(13:22-13:27, driven by the minimap to its end, 4th; CPU 1020 / GPU 460.8 / memory 1600 MHz), merged into pgo-inplace
(568 .gcda files, 1.0.0's profile kept as pgo-inplace_100), then `-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON
-DBANJO_RENUT_RELEASE_SHADERS=ON -DSASRT_HOT_IN_PLACE=ON -DSASRT_HOT_GUARD_FORMS=OFF -DPGR4_PIN_HOT_CODE=OFF` on the fast
PC (24 minutes, no profile mismatch warnings; then the gain's one file again): out/con_1218/rel101.nro (1.0.0: 126,082,392
bytes), symbols out/prof/rel101.elf. Built-in settings: `log_level = "off"`, `log_file_writer = false` (crash logs only).

**The installer (pgr4-nx-installer 1.0.1):** the DKSH cache tag bnx7 (1.0.0's NRO read bnx6), wasm/uam and wasm/renut_hlsl
built from this tree (uam patches 1-19), py/ synced (tools/sync_from_base.py now names glsl_pass_exclude.txt and
twinsel_shaders.txt). Shaders predicted again from the console's pipeline list (out/release1218/console_list.bin, 4,768
records): tools/deko3d_variant_predict.py with the build's shader table (23,538 pipelines), crossed by
tools/deko3d_variant_cross.py --merge (42,475 lines in out/release1218/cross.txt); 97 %: 6,949 variants, 98 %: 15,387
(1.0.0: 8,780 and 18,742). test/full_node.mjs with the disc, the update and the DLC: 980 shaders, 7,698 variants, the page's
GLSL the port's for 768 shaders, 210 differing only in the numbering of temporaries (DXC's version) and 2 in a vector's
spelling; test/check_zip.py OK. The NRO in the repository as gzip (44.9 MB; GitHub takes no file over 100 MB).

