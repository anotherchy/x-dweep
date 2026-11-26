# x-dweep

[English](README.md) | [中文](README.zh-CN.md)

Dweep Gold, a 1999 Windows puzzle game, rebuilt as a native Apple Silicon program for macOS and iOS. It is not an emulator and does not use Wine or Rosetta. The game's x86 code is translated into C++ ahead of time and compiled for arm64. The Windows APIs it calls (Win32 as MFC uses it, DirectDraw, DirectSound, MCI) are reimplemented on top of SDL3, Metal, CoreText and AudioToolbox.

It is built on [x86recomp](https://github.com/JTM-rootstorm/x86recomp), as [MacNativeGames](https://github.com/ly05010419/MacNativeGames) uses it for Red Alert 2. [docs/porting-notes.md](docs/porting-notes.md) describes what this game needed beyond that.

## Legal

You need your own copy of Dweep Gold. This repository contains no game files: no program, graphics, sounds, music or levels. It holds the build tools, the patches to the runtime, and what the recompiler needs to know about `Dweep.exe`: function and jump table addresses (`config/symbols`, exported with Ghidra) and fixes (`config/dweep.manifest`). Everything else is made on your machine from your own files.

The app you build contains the game, so it is for your own use only. Do not share it. The iOS build also contains macOS's General MIDI sound bank (`gs_instruments.dls`), which belongs to Apple. That is another reason not to share it.

This is an independent project. It is not affiliated with Dexterity Software. Dweep is a trademark of Dexterity Software.

## Status

On a Mac it runs from the splash screen through the menus into the levels, with text. Sound effects and music are implemented; so far they have been checked through their API calls and an offline render, not by ear. The iOS build compiles into an IPA and gets through start-up in the iOS Simulator; it has not been run on a device yet. Nobody has played the whole game through, and the level editor, saving and custom levels are untested.

## Requirements

- A Mac with Apple Silicon, Xcode (with the iOS platform for iOS builds), and Homebrew:
  `brew install cmake ninja pkgconf sdl3 ffmpeg llvm@22 glslang spirv-cross`
- Dweep Gold 1.40 for Windows. The build checks `Dweep.exe` against `config/symbols/sha256.txt` and stops if it is another version.

Put the contents of your Dweep Gold folder (`Dweep.exe`, `Dweep.DAT`, the `.DWP` and `.DWM` files, `Levels/`) in `game/install/`. Git ignores that folder.

## Build for macOS

```sh
scripts/build.sh          # builds the recompiler, translates Dweep.exe, builds build/main/dweep
scripts/make_app.sh       # wraps it in build/Dweep Gold.app
open "build/Dweep Gold.app"
```

The first build takes a few minutes. After changing only the runtime or `src/`, `scripts/rebuild.sh` rebuilds without translating again. Settings and saves go to `~/Library/Application Support/dweep/`.

## Build for iOS and iPadOS

```sh
scripts/build.sh            # the translated code, made on the Mac
scripts/ios/build_ipa.sh    # builds build/Dweep-Gold.ipa, unsigned
```

The first run cross-compiles SDL3, glslang, SPIRV-Cross and a minimal ffmpeg into `build/ios-deps/`. The game files go into the app. Saves and the log (`dweep-log.txt`) are in the app's Documents. The app icon is taken from `Dweep.exe` at build time. Sign and install the IPA with SideStore, AltStore or your own certificate. It needs iOS 17 or later.

On a touch screen, a tap is a left click. A long press or a two-finger tap is a right click.

iOS has no General MIDI sound bank of its own, so the build copies macOS's `gs_instruments.dls` (about 2 MB) into the app, and the music sounds as it does on the Mac. Without it the music falls back to a plain default synthesizer.

`IOS_SIM=1 scripts/ios/build_ipa.sh` builds for the iOS Simulator instead. It only checks start-up: the Simulator's Metal does not meet SDL_GPU's requirements, so the game stops when it creates its graphics device.

## Repository layout

| Path | What it is |
|---|---|
| `src/main.cpp` | The game's configuration and entry point, for macOS and iOS |
| `config/symbols/` | Ghidra's function and jump table lists for `Dweep.exe` (addresses only) and its SHA-256 |
| `config/dweep.manifest` | Recompiler fixes, each with its reason |
| `scripts/` | Build scripts; `run_attempt.sh` and `shoot.sh` for test runs |
| `scripts/ios/` | iOS dependencies and the IPA build |
| `tools/` | Import coverage, jump table check, icon extraction, window listing |
| `third_party/x86recomp/` | The recompiler and runtime; changes listed in its `UPSTREAM.md` |

## Credits

- [x86recomp](https://github.com/JTM-rootstorm/x86recomp) (MIT): the recompiler and runtime.
- [MacNativeGames](https://github.com/ly05010419/MacNativeGames) (MIT): the copy of x86recomp this one starts from, and the iOS and test-run scripts adapted here.
- Dweep Gold is by Dexterity Software.

## License

MIT, see [LICENSE](LICENSE). `third_party/x86recomp` keeps its own license.
