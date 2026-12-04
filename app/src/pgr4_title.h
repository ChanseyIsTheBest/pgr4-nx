// pgr4-nx (2026-12-04; pgr3-nx's pgr3_title.h, 2026-12-01): which of Project Gotham Racing 4's two executables this
// process runs.
//
// The disc holds default.xex (the game) and gw.xex (Geometry Wars: Waves, which the game's arcade machine starts).
// Both are generated into this one executable (app/generated: renut_*, app/generated_gw: gw_*, the shared helper names
// prefixed by tools/gw_codegen.py). The game starts Geometry Wars with XamLoaderLaunchTitle("GAME:\gw.xex")
// (sub_826B1828) after XamLoaderSetLaunchData; Geometry Wars goes back with XamLoaderLaunchTitle("GAME:\default.xex")
// (sub_82059A50), and PGR4 reads its launch data back (XamLoaderGetLaunchData, sub_8267DDA8). The SDK's loader
// (sdk/src/kernel/xam/xam_info.cpp, xam_relaunch_titles) leaves the launch data in relaunch.bin
// and the executable's name in relaunch_title.txt beside the NRO / exe and starts this program again; at its start
// Selected() reads (and removes) relaunch_title.txt. For tests, --pgr4_title=gw on the command line starts Geometry
// Wars directly.
#pragma once

#include <string>

#include <rex/image_info.h>

namespace pgr4::title {

enum class Title { kGame, kGeometryWars };

// Decided once, at the first call (RenutApp::Create).
Title Selected();
inline bool IsGeometryWars() { return Selected() == Title::kGeometryWars; }

// The generated image of the selected executable (PPCImageConfig or GwPPCImageConfig).
const rex::PPCImageInfo& ImageInfo();

// The guest path of the selected executable: "game:\default.xex" or "game:\gw.xex".
std::string XexPath();

}  // namespace pgr4::title
