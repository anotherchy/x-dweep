# x-dweep

[English](README.md) | [中文](README.zh-CN.md)

把 1999 年的 Windows 益智游戏 Dweep Gold 重建成 Apple 芯片上的原生程序，支持 macOS 和 iOS。这不是模拟器，也不用 Wine 或 Rosetta。游戏的 x86 代码在构建时翻译成 C++，再编译成 arm64。游戏调用的 Windows 接口（MFC 用到的 Win32、DirectDraw、DirectSound、MCI）用 SDL3、Metal、CoreText 和 AudioToolbox 重新实现。

底层是 [x86recomp](https://github.com/JTM-rootstorm/x86recomp)，用法和 [MacNativeGames](https://github.com/ly05010419/MacNativeGames) 移植红警 2 时一样。这个游戏额外需要的工作写在 [docs/porting-notes.md](docs/porting-notes.md)（英文）。

![第一关在 Apple 芯片的 Mac 上原生运行](docs/dweep1.jpg)

![第一关在 iPhone 上运行](docs/dweep-ios.jpg)

## 法律

你需要自己的 Dweep Gold。仓库里没有任何游戏文件：没有程序、图像、声音、音乐或关卡。唯一的游戏画面就是上面两张截图。仓库里只有构建工具、对运行时的修改，以及重编译器需要的 `Dweep.exe` 信息：函数和跳转表的地址（`config/symbols`，用 Ghidra 导出）和修正（`config/dweep.manifest`）。其余的一切都在你自己的电脑上用你自己的文件生成。

构建出的 App 里包含游戏本身，只能自己用，不要分享。iOS 版还包含 macOS 的 General MIDI 音色库 `gs_instruments.dls`，这个文件属于 Apple，这也是不能分享的原因之一。

本项目是独立项目，与 Dexterity Software 无关。Dweep 是 Dexterity Software 的商标。

## 现状

Mac 和 iPhone 上都可以从启动画面经过菜单进入关卡，文字、音效和音乐都正常。还没有人完整通关，关卡编辑器、存档和自定义关卡都没测过。

## 需要

- Apple 芯片的 Mac、Xcode（构建 iOS 版需要装 iOS 平台）和 Homebrew：
  `brew install cmake ninja pkgconf sdl3 ffmpeg llvm@22 glslang spirv-cross`
- Windows 版 Dweep Gold 1.40。构建时会用 `config/symbols/sha256.txt` 核对 `Dweep.exe`，版本不对会停下。

把 Dweep Gold 文件夹里的内容（`Dweep.exe`、`Dweep.DAT`、`.DWP` 和 `.DWM` 文件、`Levels/`）放进 `game/install/`。git 会忽略这个目录。

## 构建 macOS 版

```sh
scripts/build.sh          # 编出重编译器，翻译 Dweep.exe，编出 build/main/dweep
scripts/make_app.sh       # 包成 build/Dweep Gold.app
open "build/Dweep Gold.app"
```

第一次构建要几分钟。只改了运行时或 `src/` 时，用 `scripts/rebuild.sh` 重新编译，不用重新翻译。设置和存档在 `~/Library/Application Support/dweep/`。

## 构建 iOS 和 iPadOS 版

```sh
scripts/build.sh            # 先在 Mac 上生成翻译好的代码
scripts/ios/build_ipa.sh    # 生成未签名的 build/Dweep-Gold.ipa
```

第一次运行会把 SDL3、glslang、SPIRV-Cross 和一个精简的 ffmpeg 交叉编译到 `build/ios-deps/`。游戏文件会打进 App，存档和日志 `dweep-log.txt` 在 App 的"文稿"里。App 图标在构建时从 `Dweep.exe` 里取出来。用 SideStore、AltStore 或自己的证书签名安装。需要 iOS 17 或更新。

触屏操作：点一下是左键，长按或两指点是右键。

iOS 没有自带 General MIDI 音色库，所以构建时会把 macOS 的 `gs_instruments.dls`（约 2 MB）拷进 App，音乐听起来和 Mac 上一样。没有这个文件时，音乐会退回到很简单的默认音色。

`IOS_SIM=1 scripts/ios/build_ipa.sh` 生成 iOS Simulator 版本，只用来检查启动流程。Simulator 的 Metal 达不到 SDL_GPU 的要求，所以游戏会在创建图形设备时停下。

## 目录

| 路径 | 内容 |
|---|---|
| `src/main.cpp` | 游戏配置和入口，macOS 和 iOS 共用 |
| `config/symbols/` | Ghidra 导出的 `Dweep.exe` 函数表和跳转表（只有地址），以及它的 SHA-256 |
| `config/dweep.manifest` | 重编译器的修正，每条都写了原因 |
| `scripts/` | 构建脚本；`run_attempt.sh` 和 `shoot.sh` 用于测试运行 |
| `scripts/ios/` | iOS 依赖和 IPA 构建 |
| `tools/` | 导入覆盖率、跳转表检查、图标提取、窗口列表 |
| `third_party/x86recomp/` | 重编译器和运行时，改动列在它的 `UPSTREAM.md` 里 |

## 致谢

- [x86recomp](https://github.com/JTM-rootstorm/x86recomp)（MIT）：重编译器和运行时。
- [MacNativeGames](https://github.com/ly05010419/MacNativeGames)（MIT）：本仓库的 x86recomp 基于它的副本，iOS 和测试运行脚本也改自它。
- Dweep Gold 由 Dexterity Software 开发。

## 许可

MIT，见 [LICENSE](LICENSE)。`third_party/x86recomp` 保留它自己的许可。
