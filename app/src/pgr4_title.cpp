// pgr4-nx (2026-12-04; pgr3-nx's pgr3_title.cpp, 2026-12-01): which of Project Gotham Racing 4's two executables this
// process runs (pgr4_title.h).

#include "pgr4_title.h"

#include <cstdio>
#include <cstring>
#include <string>

#include <rex/filesystem.h>
#include <rex/logging.h>

#include "generated/renut_init.h"  // PPCImageConfig: default.xex

#if defined(_WIN32)
#include <windows.h>
#endif
#if defined(__SWITCH__)
extern "C" char** __system_argv;
extern "C" int __system_argc;
#endif

#include <rex/cvar.h>

#if PGR4_GEOMETRY_WARS
// app/generated_gw/gw_init.cpp (tools/gw_codegen.py names it GwPPCImageConfig).
extern const rex::PPCImageInfo GwPPCImageConfig;
#endif
// sdk/src/kernel/xam/xam_info.cpp: the other executables this program carries (XamLoaderLaunchTitle starts the program
// again with one of them).
REXCVAR_DECLARE(std::string, xam_relaunch_titles);

namespace pgr4::title {
namespace {

// The file the SDK's loader writes beside the program (sdk/src/kernel/xam/xam_info.cpp, RelaunchTitleFile).
std::string RelaunchTitleFile() {
  return (rex::filesystem::GetExecutableFolder() / "relaunch_title.txt").string();
}

bool CommandLineHas(const char* text) {
#if defined(_WIN32)
  const char* line = GetCommandLineA();
  return line && std::strstr(line, text);
#elif defined(__SWITCH__)
  for (int i = 1; i < __system_argc; ++i)
    if (__system_argv[i] && std::strstr(__system_argv[i], text)) return true;
  return false;
#else
  return false;
#endif
}

bool CommandLineAsksForGeometryWars() {
  return CommandLineHas("--pgr4_title=gw");
}

// pgr4-nx (2026-12-04, pgr3-nx's switch): whether the arcade machine's launch of gw.xex runs it. --pgr4_geometry_wars=false
// on the command line brings the fail-safe back (the game again; the choice is made before the tomls are read, so the
// command line is what counts).
bool GeometryWarsReady() {
  return !(CommandLineHas("--pgr4_geometry_wars=false") || CommandLineHas("--pgr4_geometry_wars=0"));
}

Title Decide() {
#if PGR4_GEOMETRY_WARS
  // The loader's list: gw.xex is carried (unless a toml names something else).
  if (REXCVAR_GET(xam_relaunch_titles).empty())
    REXCVAR_GET(xam_relaunch_titles) = "gw.xex";
#endif
  Title title = Title::kGame;
  std::string why = "the game";
  const std::string file = RelaunchTitleFile();
  if (FILE* f = std::fopen(file.c_str(), "rb")) {
    char name[260] = {};
    const size_t n = std::fread(name, 1, sizeof(name) - 1, f);
    std::fclose(f);
    std::remove(file.c_str());
    name[n] = 0;
    std::string s(name);
    for (auto& c : s) c = char(std::tolower(unsigned(c)));
    if (s.find("gw.xex") != std::string::npos) title = Title::kGeometryWars;
    why = "relaunch_title.txt: '" + s + "'";
    if (title == Title::kGeometryWars && !GeometryWarsReady()) {
      // The fail-safe: the game again, as when Geometry Wars' player quits. The launch data PGR4 left for gw.xex
      // (relaunch.bin, beside relaunch_title.txt) is not for default.xex's own reader (sub_8267DDA8): removed.
      std::remove((rex::filesystem::GetExecutableFolder() / "relaunch.bin").string().c_str());
      title = Title::kGame;
      why += "; --pgr4_geometry_wars=false: the game again (the fail-safe)";
    }
    // pgr4-nx (2026-12-04): Geometry Wars: Waves imports no XamLoaderGetLaunchData, so PGR4's byte for it (relaunch.bin)
    // would stay beside the program (the PC's gwtrip3) until the next XamLoaderLaunchTitle: removed here.
    if (title == Title::kGeometryWars)
      std::remove((rex::filesystem::GetExecutableFolder() / "relaunch.bin").string().c_str());
  } else if (CommandLineAsksForGeometryWars()) {
    title = Title::kGeometryWars;
    why = "--pgr4_title=gw";
  }
  std::fprintf(stderr, "[pgr4] starting %s (%s)\n",
               title == Title::kGeometryWars ? "Geometry Wars: Waves (gw.xex)" : "Project Gotham Racing 4 (default.xex)",
               why.c_str());
  return title;
}

}  // namespace

Title Selected() {
  static const Title title = Decide();
  return title;
}

const rex::PPCImageInfo& ImageInfo() {
#if PGR4_GEOMETRY_WARS
  if (IsGeometryWars())
    return GwPPCImageConfig;
#endif
  return PPCImageConfig;
}

std::string XexPath() {
  return IsGeometryWars() ? "game:\\gw.xex" : "game:\\default.xex";
}

}  // namespace pgr4::title
