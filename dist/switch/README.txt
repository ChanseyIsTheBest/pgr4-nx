pgr4-nx: Project Gotham Racing 4 (Xbox 360, title 4D5307F9, title update 2) on the Nintendo Switch
===================================================================================================

A ReXGlue static recompilation on the renut-nx ultimate base: its SDK fork, its post-codegen CPU passes and reNut's
Direct3D-level renderer on plume's deko3d back end (no NVK, no PM4 ring, no EDRAM model), taught Direct3D 9 of XDK
2.0.6132 (this game's, and Halo 3's). Both executables of the disc are in the program: the game (default.xex) and
Geometry Wars: Waves (gw.xex, the game's arcade machine). Your own game files are needed; nothing of the game is in
this package except the recompiled code and the compiled shader cache.

Credits: reNut's renderer by masterspike52 (its author permits its reuse in these ports), the ultimate base and the ports
whose fixes it carries (docs/ultimate-fixes.md), pgr3-nx (the same studio's previous game: the second executable, the
Bink movies as H.265, the music as Opus, the shader round), halo3-nx (XDK 2.0.6132's device layout, D3DVertexShader_Bind),
renut-nx, sa2-nx (input, CPU items), NetherSX2_nx by NaGaa95 (the four-core layout, MIT), battd_nx (the GPU arena),
bejeweled3-nx and the zuma ports (the hot-function method), hexic2-nx (the WMA title-playlist player), kameo-nx, blur-nx,
rr6-nx and culdcept-nx (the Bink movies as H.265, the NVDEC decoder), pacman-nx (the automatic front buffer). GPL-3.0
where the sources are.

SD card layout
--------------
sdmc:/switch/pgr4-nx/pgr4-nx.nro          the program
sdmc:/switch/pgr4-nx/pgr4.toml            settings, the only toml the NRO reads (see "The tomls")
sdmc:/switch/pgr4-nx/deko3d_shaders.bin   the prebuilt shader cache (compiled from this port's shaders)
sdmc:/switch/pgr4-nx/game_root/           the disc's files: default.xex, gw.xex, Game/, Movies/, gw/, UI/, loc/ ...
                                          with title update 2's default.xexp and gw.xexp beside the .xex files
                                          (extract the update's package; the ISO itself is not read)
sdmc:/switch/pgr4-nx/update/              title update 2's Pgr4TitleUpdate.bin (the game opens UPDATE:\Pgr4TitleUpdate.bin)
sdmc:/switch/pgr4-nx/dlc/                 your DLC packages as they are (Xbox 360 LIVE files, content type 2, e.g.
                                          Vehicle Pack 1), read in place at every start (nothing unpacked)

The tomls
---------
The settings are compiled into the NRO (app/pgr4_switch_defaults.toml), and it reads one file over them: pgr4.toml.
A toml under any other name does nothing, so to use one of these, copy it over pgr4.toml.

pgr4.toml (the package's)   renut_play.toml: no log, no profiler, no diagnostics (crash logs only).
configs/renut.toml          the shipped settings with the log, the profiler and the diagnostics on (720 lines
                            handheld and docked, the docked picture shown at 1080; no MSAA, SMAA on).
configs/renut_play.toml     as pgr4.toml.
configs/renut_ab.toml       renut.toml with an in-run A/B list, 30 s halves, target 1 (does nothing on the Switch) as
                            the control.
configs/renut_verify.toml   every Renut verify mode on (slow; the log's verify lines must count 0 differences).
configs/renut_pgo.toml      the shipped settings with only the crash logs (a PGO build's toml).
configs/ (the others)       options that change the picture, one key away from renut.toml each, for you to decide on:
                            1080 lines docked, dynamic resolution, 4x MSAA docked (PGR3's release choice), and
                            alpha to coverage as the GPU's dither (blur-nx's LOD-fade fix, PGR3's at your word: PGR4
                            fades models the same way, 2,203 of a race frame pair's 9,409 draws).

What works (2026-12-04)
-----------------------
PC: the logos and movies, the front end, a new profile, Catch Me If You Can's first street race at St Petersburg
driven to lap 3 (the HUD, the crowds, the motion blur, the music through XMP and the sound); Geometry Wars: Waves
(the title, the menus, the waves, the glow) and the arcade's round trip both ways; Vehicle Pack 1 read in place.
Ryujinx (the emulator): the same race driven to lap 2 from the menus; the movies from H.265 and the music from Opus
(a game folder made as below), the prebuilt shader cache (no draw waited for a shader compile). Not run on a console.

Smaller game files (optional)
-----------------------------
The program also reads re-encoded stand-ins beside the game's files, made from your own copy with the port's tools
(they are never shipped): NAME.bik.hevc[.lz4b] (the movies as H.265, 423 -> 186 MB; NVDEC decodes them),
NAME.wma.opus / NAME.mp3.opus (the music as Opus at 96 kbit/s, 640 -> 377 MB) and NAME.lz4b (LZ4-packed data). Leave
the original out when its stand-in is there (tools/pgr4_movies_hevc.py, tools/pgr4_music_opus.py). The web installer
makes them from your disc in the browser.

Frame rate
----------
frame_cap = "Game" (the default): the game's own pace, 30 frames a second as on the Xbox 360. "Off": up to 60.

Profiling
---------
The ELF (pgr4-nx.elf) and the source snapshot (source_<commit>.tgz) are the ones this NRO was built from: a console
profile maps to source lines with them. To make one: copy configs/renut.toml over pgr4.toml (switch_profile_stacks
= true samples every thread's code), play, and send back sdmc:/switch/pgr4-nx/logs/renut_*.log and
sdmc:/switch/rex_profile.log. PACKAGE_NOTES.txt says what to test.
