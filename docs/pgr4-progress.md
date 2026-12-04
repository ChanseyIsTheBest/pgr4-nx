# pgr4-nx progress log

AEST. The details and evidence are in [pgr4-notes.md](pgr4-notes.md).

| When | What |
|---|---|
| 12-04 09:15 | The request; stop at 09:15 on 12-05. The prompt: `D:\projectgothamracing4\pgr4-porting-prompt.md`. |
| 12-04 09:20 | The disc extracted (1,033 files), the title update #2 (`default.xexp`, `gw.xexp`, `Pgr4TitleUpdate.bin`) and Vehicle Pack 1 (93 files). |
| 12-04 09:25 | `pgr4-nx` made from the base's files (3551a0bd, ports 1-550); the untracked build inputs copied; Katamari's layer out (pgr3-nx's strip replayed); `app/assets` a junction to the game. |
| 12-04 09:45 | Code generation clean: 4 + 3 declared functions, pointer / gap sweeps (75 + 86), jump tables checked, setjmp / longjmp, the register diet audited (no `share_registers`). |
| 12-04 10:20 | The first PC build: 158 shaders failed (NORMAL2, POSITION5/6, TANGENT1); the translator fixed, 0 failures. The intro movie plays through Renut. |
| 12-04 10:30 | The front end reached (Select Driver); the rectangle-list pipelines failed on D3D12: the host geometry shaders lacked TANGENT1. Fixed. |
| 12-04 10:40 | **A race on the PC**: menus to Catch Me If You Can's first street race, St Petersburg, the grid and the start. |
| 12-04 10:55 | Driven race on the PC (throttle held): three laps, the music and sound playing, no draws lost. Step 1 (boot to gameplay on the PC) done. |
| 12-04 11:30 | Geometry Wars: Waves generated (4,724 functions; 2 thunk targets, setjmp / longjmp, sweeps 19 + 40); 312 of PGR4's hooks twinned in gw.xex (same XDK), its SetBlendState bound; `src/pgr4_title.cpp` chooses the executable. |
| 12-04 12:00 | **Geometry Wars: Waves runs on the PC** (title, menus, waves, game over at 58 fps) after three fixes: two Katamari data addresses Renut still used (one written into PGR4's memory), gw's D3DVertexShader_Bind bound, the automatic front buffer. |
| 12-04 12:25 | The arcade round trip on the PC both ways (gw.xex's "Return to PGR4" relaunches PGR4; a relaunch naming gw.xex starts Geometry Wars). Step 2 (gw.xex) done on the PC. |
| 12-04 12:55 | **The Switch NRO in Ryujinx**: 1,004 shaders compiled for deko3d (0 failed), the NRO 63 MB, a race at St Petersburg driven in the emulator (ryu1); the DKSH variant cache from it (3,519 variants). The Bink H.265 hook and pgr3-nx's XMA and movie-id fixes in (built on the PC). |
| 12-04 14:40 | Movies 423.5 -> 186.4 MB (H.265), music 640.2 -> 376.7 MB (Opus); both play in Ryujinx from the stand-ins (the Bink hook reached once `direct_calls.py --redo` ran). SMAA after the composite `DFF1E0F0383C494B`; the four log-decided keys; the renderer's checks all clean; the audio: five channels, stereo ignored. |
| 12-04 14:50 | 496 machine copies from the Ryujinx race profile; the guard through the race: 465 reached, 9.4 M calls compared, one NaN-sign difference; the NRO with them plays the race in Ryujinx. The web installer (local) builds the whole package in Node; the console package next. |
| 12-04 15:05 | The user: "LZ4 everything", then "copy game nro and shaders and game files to my sd card's switch folder": the packed folder (6.19 -> 5.49 GB; the sound banks as Opus too, 175.7 -> 123.0 MB) plays to the race in Ryujinx; F:\switch\pgr4-nx: the rc1 NRO and DKSH cache (md5 checked), pgr4.toml, configs, update/, dlc/, game_root (1,035 files, every size the same, key files md5 checked). |
