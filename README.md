<p align=center><img src="docs/icon.jpg" width=256 alt=""></p>

<h1 align=center>pgr4-nx</h1>

<p align=center>Project Gotham Racing 4 (Xbox 360) on the Nintendo Switch, as homebrew.<br>
Version 1.0.0 by ChanseyIsTheBest.</p>

## Install

Use the web installer with your own copy of the game (the Xbox 360 disc) and Title Update #2; the DLC packs are
optional:
**https://chanseyisthebest.github.io/pgr4-nx-installer/**

It makes the whole `switch/pgr4-nx/` folder for your SD card, in your browser: nothing is uploaded. It can re-encode the
movies to H.265 and the music and sounds to Opus, and packs the rest, so the game takes about 5.5 GB. The
NRO alone is on the [releases page](https://github.com/ChanseyIsTheBest/pgr4-nx/releases), for updating an installed copy.

## Features

- The whole game with Title Update #2, Geometry Wars: Waves, and the DLC packs when you have them.
- A native Switch renderer: the 3D image at 720 lines handheld and 900 on the TV, with 2x MSAA, at the game's own 30
  frames a second.
- The game menu (hold A+B+X+Y+L+R): resolution, MSAA and anti-aliasing (SMAA or FXAA) for each mode, the upscaler
  (bilinear or FSR 1), a frame rate cap from 30 to 60, frame generation (LSFG, with your own Lossless Scaling), brightness,
  rumble, the button layout and achievements.
- Built with PGO and LTO, trained on a St Petersburg street race; logging off except crash reports.
- Prefetch rules made for this game, which ask for its data before it needs it
  ([docs/memory-predictor.md](docs/memory-predictor.md)).

## Known problems

- The PC build can hang after a few minutes of driving (a car's wheel position becomes invalid). The Switch build has not
  shown it.

## Building

This repository holds no game files: the build makes the recompiled code and the shaders from your own copy. About
forty of the game's hottest functions have hand-written native versions here (`app/src/cpu/hot`).
See [docs/building.md](docs/building.md); every finding of this port is in [docs/pgr4-notes.md](docs/pgr4-notes.md).

## Credits

- **ChanseyIsTheBest**: this port and the base it is built on,
  [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), and the ports whose fixes and
  tools it carries ([docs/ultimate-fixes.md](docs/ultimate-fixes.md)): [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx),
  [sa2-nx](https://github.com/ChanseyIsTheBest/sa2-nx), [blur-nx](https://github.com/ChanseyIsTheBest/blur-nx),
  [pgr3-nx](https://github.com/ChanseyIsTheBest/pgr3-nx) (the same studio's previous game),
  [rr6-nx](https://github.com/ChanseyIsTheBest/rr6-nx), [sasrt-nx](https://github.com/ChanseyIsTheBest/sasrt-nx),
  [ssasr-nx](https://github.com/ChanseyIsTheBest/ssasr-nx), NetherSX2_nx, battd_nx and the bejeweled3-nx / zuma ports.
- **reNut and [masterspike52](https://github.com/masterspike52/reNut)**: Renut's Direct3D-level renderer (reused with
  its author's permission).
- **[Tom Clay](https://github.com/rexglue/rexglue-sdk)**: the ReXGlue SDK, built on the work of the
  **[Xenia](https://xenia.jp)** team.
- **[StevensND](https://github.com/StevensND/nfsmw-nx)**, **[nebadasSwifty](https://github.com/nebadasSwifty/masseffect-nx)**,
  **[hedge-dev](https://github.com/hedge-dev/XenosRecomp)**, **[plume](https://github.com/renderbag/plume)**,
  **[deko3d](https://github.com/devkitPro/deko3d)** and **[uam](https://github.com/devkitPro/uam)** by fincs,
  **[devkitPro](https://devkitpro.org)**, **[switchbrew](https://github.com/switchbrew/libnx)**,
  **[KhronosGroup](https://github.com/KhronosGroup/SPIRV-Cross)**, and the other libraries in
  [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Legal

No affiliation with Bizarre Creations, Microsoft or Nintendo. Project Gotham Racing is a trademark of Microsoft; the
cars and brands in the game are trademarks of their owners. You must provide your own legally obtained copy of the
game. Running homebrew requires custom firmware, which violates Nintendo's terms of service and can get a console banned.

The source code is under the GPL-3.0 License ([LICENSE](LICENSE)), like the ports it builds on; the SDK keeps its
BSD-3-Clause license ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
