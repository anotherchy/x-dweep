// Dweep Gold (Dweep.exe, 2002-09-26 build), recompiled.
//
//   dweep [--game <install dir>] [game arguments...]
//
// The install dir defaults to DWEEP_GAME_DIR, then to the build's
// game/install. On iOS the game files are in the app bundle (Game/, put
// there by scripts/ios/build_ipa.sh); saves, settings and the log
// (dweep-log.txt) go in the app's Documents.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "runtime/lifted.h"
#include "runtime/runtime.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if TARGET_OS_IOS
// SDL runs UIApplicationMain and calls main (as SDL_main) on the main thread.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#endif

namespace {

constexpr const char* kGuestDir = "C:\\Program Files\\Dweep Gold";

recomp::GameConfig Config() {
  recomp::GameConfig g;
  g.id = "dweep";
  g.guest_dir = kGuestDir;
  g.exe_name = "Dweep.exe";
  // A small 640x480 game: show it in a window rather than taking the screen.
  g.fullscreen = recomp::GameConfig::Fullscreen::Window;
  // A touch screen drives the mouse with gestures: a tap is a left click,
  // a hold or a two-finger tap a right click (Dweep cancels and rotates
  // with the right button).
  g.touch = recomp::GameConfig::Touch::Pointer;
  return g;
}

}  // namespace

int main(int argc, char** argv) {
  recomp::RegisterLiftedFunctions(recomp::kLiftedFunctions, recomp::kLiftedFunctionCount);
  const char* env = std::getenv("DWEEP_GAME_DIR");
#if TARGET_OS_IOS
  const char* home = std::getenv("HOME");
  const std::string docs = std::string(home ? home : ".") + "/Documents";
  std::freopen((docs + "/dweep-log.txt").c_str(), "w", stderr);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  setenv("XDG_DATA_HOME", docs.c_str(), 1);
  const char* base = SDL_GetBasePath();  // the app bundle, ending in '/'
  std::string game_dir = env ? env : std::string(base ? base : "./") + "Game";
#else
  std::string game_dir = env ? env : DWEEP_DEFAULT_GAME_DIR;
#endif
  std::string args;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "--game" && i + 1 < argc) {
      game_dir = argv[++i];
      continue;
    }
    args += (args.empty() ? "" : " ") + a;
  }
  const std::filesystem::path exe = std::filesystem::path(game_dir) / "Dweep.exe";
  if (!std::filesystem::is_regular_file(exe)) {
    std::fprintf(stderr, "dweep: %s not found (pass --game <install dir>)\n", exe.c_str());
#if TARGET_OS_IOS
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Dweep Gold",
                             "Dweep.exe is missing from the app: build it with "
                             "scripts/ios/build_ipa.sh.",
                             nullptr);
#endif
    return 2;
  }
  return recomp::RunProcess(Config(), exe.string(), game_dir, args);
}
