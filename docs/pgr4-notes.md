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
