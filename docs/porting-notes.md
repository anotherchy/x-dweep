# Porting notes

What Dweep Gold needed on top of x86recomp as MacNativeGames uses it for Red Alert 2. Each section says what went wrong, why, and what fixed it. The runtime changes are listed file by file in [third_party/x86recomp/UPSTREAM.md](../third_party/x86recomp/UPSTREAM.md).

## The executable

`Dweep.exe` is a 512 KB PE32 built with Visual C++ 6. It links MFC 4.2 statically, is not packed, and has no relocations (fixed base 0x400000). Ghidra finds 1,512 functions and 110 jump tables. The lifter adds 578 functions it finds through code and data pointers and emits 75,000 instructions. Of the 258 imported functions, 184 were already implemented by the runtime. The missing ones were almost all Win32 calls that MFC makes, plus MIDI playback through MCI. `tools/hle_coverage.py` makes this count.

The game draws in software into a 640x480 16-bit DirectDraw surface and copies it to the primary surface itself. It never uses Blt or Flip.

## MFC needs the WH_CBT hook

MFC registers its window classes with `DefWindowProc` as the window procedure. It installs a `WH_CBT` hook before calling `CreateWindowEx`. On `HCBT_CREATEWND` the hook subclasses the new window with `AfxWndProc` and stores the HWND in the `CWnd`. The runtime used to ignore hooks. The window was created, but the `CWnd` never learned its HWND and no message reached the game. The first symptom was a black window and a `PostMessage` to HWND 0.

`CreateWindowEx` now calls the thread's newest CBT hook with `HCBT_CREATEWND` before `WM_NCCREATE`, as Windows does.

## C++ exceptions and the continuation jump

At start-up, MFC's command line handling opens an empty file name. It fails and throws a `CFileException`, which the game catches. The same happens on Windows.

MSVC 6's runtime leaves a catch block through `_JumpToContinuation`: it restores esp and ebp of the frame that caught and jumps to the code after the try block. That jump is a non-local exit. The manifest marks it with `resume 004255FB`, so the lifter throws a GuestResume there.

That was not enough. `_JumpToContinuation` writes fs:[0], so the lifter wrapped it in a try/catch of its own. The function had just loaded the target frame's ebp, so its own catch matched the GuestResume and resumed in the wrong host frame. The continuation's `ret` then returned to address 0. The lifter now never makes a function with a `resume` site resumable itself.

## Jump tables Ghidra cut short

Ghidra lists the targets it has proven reachable, not the whole table. Starting a level hit a switch whose case was missing: "branch at 0040C091 to 0040C0A3 outside lifted code". `tools/find_jumptables.py` compares every `jmp [4*reg + table]` with the bound of the `cmp reg, N; ja` before it. It found 20 short tables. Four of them are the CRT's memmove tail copies, which index backwards and are fine as they are. The other 16 are `jumptable` lines in the manifest.

## Text is GDI on DirectDraw surfaces

All text (menus, tips, level names) is drawn by `IDirectDrawSurface::GetDC` followed by `CreateFontIndirect`, `SelectObject` and `DrawText` or `ExtTextOut`. The fonts are Arial and Arial Bold, sized with `CreatePointFont`. The game reads `lfHeight` back with `GetObject` to scale its layout.

The runtime's GDI was stubs. `gdi_text.cpp` now keeps fonts and device context state. A surface DC is a locked surface, and text is drawn into it with CoreText. Glyphs are drawn without antialiasing, as GDI drew them then: blended edge pixels would show as a fringe on colour-keyed surfaces. `DrawText` does word wrap, alignment, `DT_CALCRECT` and `&` mnemonics.

## Music through MCI

The music is Standard MIDI Files with a `.DWM` extension, played with `mciSendString("open <file> type sequencer alias sq")` and `play sq notify`. The game loops a track when `MM_MCINOTIFY` reports that it ended. `winmm_mci.cpp` plays the files with AudioToolbox's MusicPlayer and posts the notification when the sequence ends.

The game passes paths with spaces unquoted ("C:\Program Files\Dweep Gold\..."), so the parser takes the element name up to the first keyword. The menu asks for `menu.DWM`, which is not in the game's files. Its MCI error in the log is expected.

macOS plays MIDI on its built-in GS sound bank. iOS has none, and MusicPlayer's default iOS synthesizer sounds plain. The iOS build copies the Mac's `gs_instruments.dls` into the app, and the runtime plays through an AUMIDISynth loaded with it. Rendered offline on a Mac with the same bank, that path produces audio; it has not been heard on a device yet.

## The game only runs while active

The game pauses until it gets `WM_ACTIVATEAPP`, as many games of its time do. Started from a background shell, macOS may not activate the window, and the screen stays black. That is correct behaviour, but it looks like a hang. Starting the app with `open` activates it. Automated runs set `DWEEP_TEST_FOCUS=0.5,1` so that the runtime reports a focus change. `scripts/shoot.sh` does this.

## iOS

The iOS build uses the same translated code, with the runtime linked statically (`RECOMP_STATIC`). The game files are copied into the app, and writes go to Documents. Touch drives the mouse with the runtime's pointer gestures. In the iOS Simulator the game gets through MFC start-up, file and registry access and DirectDraw set-up. It stops at the graphics device, because the Simulator's Metal does not meet SDL_GPU's requirements. A device build has not been tried yet.
