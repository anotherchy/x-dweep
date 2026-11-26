// What MFC 4.x calls beyond the games' needs so far: user32 rectangles,
// window properties, class queries, placement and the menu API (no
// window has a menu here, so menu calls answer "no such item"); gdi32
// mapping modes and clip queries; and a little of comdlg32, winspool and
// shell32.

#include <algorithm>
#include <cctype>
#include <map>
#include <string>

#include "runtime/hle/hle.h"
#include "runtime/hle/kernel32_state.h"
#include "runtime/hle/user32_internal.h"
#include "runtime/hle/user32_window.h"
#include "runtime/log.h"

namespace recomp::hle {
namespace {

using namespace user32;

// ---- rectangles (RECT: left, top, right, bottom) ---------------------------

struct Rect {
  int32_t l, t, r, b;
};
Rect GetRect(uint32_t p) {
  return {int32_t(Rd32(p)), int32_t(Rd32(p + 4)), int32_t(Rd32(p + 8)), int32_t(Rd32(p + 12))};
}
void PutRect(uint32_t p, const Rect& r) {
  Wr32(p, uint32_t(r.l));
  Wr32(p + 4, uint32_t(r.t));
  Wr32(p + 8, uint32_t(r.r));
  Wr32(p + 12, uint32_t(r.b));
}
bool Empty(const Rect& r) { return r.l >= r.r || r.t >= r.b; }

HLE("user32.dll", CopyRect, 2) {
  if (!Arg(c, 0) || !Arg(c, 1)) return 0;
  PutRect(Arg(c, 0), GetRect(Arg(c, 1)));
  return 1;
}

HLE("user32.dll", UnionRect, 3) {
  const Rect a = GetRect(Arg(c, 1)), b = GetRect(Arg(c, 2));
  Rect u;
  if (Empty(a)) u = b;
  else if (Empty(b)) u = a;
  else u = {std::min(a.l, b.l), std::min(a.t, b.t), std::max(a.r, b.r), std::max(a.b, b.b)};
  if (Empty(u)) u = {0, 0, 0, 0};
  PutRect(Arg(c, 0), u);
  return !Empty(u);
}

HLE("user32.dll", OffsetRect, 3) {
  Rect r = GetRect(Arg(c, 0));
  const int32_t dx = int32_t(Arg(c, 1)), dy = int32_t(Arg(c, 2));
  PutRect(Arg(c, 0), {r.l + dx, r.t + dy, r.r + dx, r.b + dy});
  return 1;
}

HLE("user32.dll", InflateRect, 3) {
  Rect r = GetRect(Arg(c, 0));
  const int32_t dx = int32_t(Arg(c, 1)), dy = int32_t(Arg(c, 2));
  PutRect(Arg(c, 0), {r.l - dx, r.t - dy, r.r + dx, r.b + dy});
  return 1;
}

// (lprc, POINT pt): the point is passed by value, x then y.
HLE("user32.dll", PtInRect, 3) {
  const Rect r = GetRect(Arg(c, 0));
  const int32_t x = int32_t(Arg(c, 1)), y = int32_t(Arg(c, 2));
  return x >= r.l && x < r.r && y >= r.t && y < r.b;
}

// ---- window properties -----------------------------------------------------

std::map<uint32_t, std::map<std::string, uint32_t>> g_props;  // under g_mu

// A property name: a string, or an atom in the low word.
std::string PropKey(uint32_t name) {
  if (name < 0x10000) return "#" + std::to_string(name);
  std::string s = GStr(name);
  for (auto& ch : s) ch = char(std::toupper(uint8_t(ch)));
  return s;
}

HLE("user32.dll", SetPropA, 3) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  if (!Win(Arg(c, 0))) return 0;
  g_props[Arg(c, 0)][PropKey(Arg(c, 1))] = Arg(c, 2);
  return 1;
}

HLE("user32.dll", GetPropA, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  auto w = g_props.find(Arg(c, 0));
  if (w == g_props.end()) return 0;
  auto p = w->second.find(PropKey(Arg(c, 1)));
  return p == w->second.end() ? 0 : p->second;
}

HLE("user32.dll", RemovePropA, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  auto w = g_props.find(Arg(c, 0));
  if (w == g_props.end()) return 0;
  auto p = w->second.find(PropKey(Arg(c, 1)));
  if (p == w->second.end()) return 0;
  const uint32_t v = p->second;
  w->second.erase(p);
  return v;
}

// ---- classes ---------------------------------------------------------------

const WndClass* FindClass(uint32_t name) {
  if (name < 0x10000) {
    for (const auto& [k, wc] : g_classes)
      if (wc.atom == name) return &wc;
    return nullptr;
  }
  std::string key = GStr(name);
  for (auto& ch : key) ch = char(std::tolower(uint8_t(ch)));
  auto it = g_classes.find(key);
  return it == g_classes.end() ? nullptr : &it->second;
}

// (hInstance, lpClassName, WNDCLASSA*): MFC asks before registering its
// window classes (AfxRegisterClass).
HLE("user32.dll", GetClassInfoA, 3) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  const WndClass* wc = FindClass(Arg(c, 1));
  if (!wc) {
    SetLastError(1411);  // ERROR_CLASS_DOES_NOT_EXIST
    return 0;
  }
  const uint32_t p = Arg(c, 2);
  Wr32(p, wc->style);
  Wr32(p + 4, wc->wndproc);
  Wr32(p + 8, 0);  // cbClsExtra
  Wr32(p + 12, wc->wnd_extra);
  Wr32(p + 16, Arg(c, 0));
  for (uint32_t off = 20; off < 36; off += 4) Wr32(p + off, 0);  // icon, cursor, brush, menu
  Wr32(p + 36, Arg(c, 1));
  return wc->atom ? wc->atom : 1;
}

// GCL_STYLE (-26), GCL_WNDPROC (-24), GCW_ATOM (-32); the cosmetic ones
// (cursor, icon, background) are not kept.
HLE("user32.dll", GetClassLongA, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Window* w = Win(Arg(c, 0));
  if (!w) return 0;
  std::string key = w->cls;
  for (auto& ch : key) ch = char(std::tolower(uint8_t(ch)));
  auto it = g_classes.find(key);
  if (it == g_classes.end()) return 0;
  switch (int32_t(Arg(c, 1))) {
    case -26: return it->second.style;
    case -24: return it->second.wndproc;
    case -32: return it->second.atom;
    default: return 0;
  }
}

// ---- windows ---------------------------------------------------------------

HLE("user32.dll", GetTopWindow, 1) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  auto kids = Children(Arg(c, 0));
  return kids.empty() ? 0 : kids.front();
}

// WINDOWPLACEMENT: length, flags, showCmd, ptMinPosition, ptMaxPosition,
// rcNormalPosition (44 bytes).
HLE("user32.dll", GetWindowPlacement, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Window* w = Win(Arg(c, 0));
  if (!w) return 0;
  const uint32_t p = Arg(c, 1);
  Wr32(p + 4, 0);
  Wr32(p + 8, w->minimized ? 2 : w->visible ? 1 : 0);  // SW_SHOWMINIMIZED / SW_SHOWNORMAL / SW_HIDE
  for (uint32_t off = 12; off < 28; off += 4) Wr32(p + off, 0xFFFFFFFF);
  PutRect(p + 28, {w->x, w->y, w->x + w->w, w->y + w->h});
  return 1;
}

// Only the normal rect is applied; the show state is left to ShowWindow.
HLE("user32.dll", SetWindowPlacement, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  return Win(Arg(c, 0)) ? 1 : 0;
}

HLE("user32.dll", GetMessageTime, 0) { return TickCount(); }
HLE("user32.dll", GetMessagePos, 0) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  return MkLparam(g_mouse_x, g_mouse_y);
}

HLE("user32.dll", WinHelpA, 4) { return 0; }

// A character in the low word (high word 0), or a string converted in place.
HLE("user32.dll", CharUpperA, 1) {
  const uint32_t a = Arg(c, 0);
  if (a < 0x10000) return uint32_t(std::toupper(int(a & 0xFF)));
  for (uint32_t p = a; uint8_t ch = Rd8(p); p++) Wr8(p, uint8_t(std::toupper(ch)));
  return a;
}

HLE("user32.dll", GetSysColorBrush, 1) { return 0x00E10000u | (Arg(c, 0) & 0xFF); }

// Text is drawn by DirectDraw in the games this runs; GDI text has no
// target. The extent is what an 8x16 font would give.
HLE("user32.dll", TabbedTextOutA, 8) {
  int32_t n = int32_t(Arg(c, 4));
  if (n < 0) n = int32_t(GStr(Arg(c, 3)).size());
  return MkLparam(8 * n, 16);
}
HLE("user32.dll", GrayStringA, 9) { return 1; }

HLE("user32.dll", LoadBitmapA, 2) {
  WarnF("LoadBitmapA(%08X): bitmaps are not drawn by GDI here\n", unsigned(Arg(c, 1)));
  return 0x00E20000u | (Arg(c, 1) & 0xFFFF);
}

// ---- menus -----------------------------------------------------------------
// GetMenu answers 0 for every window, so these only see menus the game
// never got from us.

HLE("user32.dll", EnableMenuItem, 3) { return 0xFFFFFFFF; }
HLE("user32.dll", CheckMenuItem, 3) { return 0xFFFFFFFF; }
HLE("user32.dll", GetMenuState, 3) { return 0xFFFFFFFF; }
HLE("user32.dll", GetMenuItemCount, 1) { return 0xFFFFFFFF; }
HLE("user32.dll", GetMenuItemID, 2) { return 0xFFFFFFFF; }
HLE("user32.dll", GetSubMenu, 2) { return 0; }
HLE("user32.dll", SetMenuItemBitmaps, 5) { return 0; }
HLE("user32.dll", ModifyMenuA, 5) { return 0; }
HLE("user32.dll", DestroyMenu, 1) { return 1; }
HLE("user32.dll", GetMenuCheckMarkDimensions, 0) { return MkLparam(13, 13); }

// ---- gdi32 -----------------------------------------------------------------
// gdi32.cpp keeps no device context state (games draw with DirectDraw);
// these follow it: mapping-mode calls succeed with the MM_TEXT identity.

// Writes the previous point or size (0,0 or 1,1) when asked for it.
uint64_t Prev(uint32_t p, int32_t v) {
  if (p) {
    Wr32(p, uint32_t(v));
    Wr32(p + 4, uint32_t(v));
  }
  return 1;
}

HLE("gdi32.dll", SaveDC, 1) { return 1; }
HLE("gdi32.dll", RestoreDC, 2) { return 1; }
HLE("gdi32.dll", SetMapMode, 2) { return 1; }  // previous: MM_TEXT
HLE("gdi32.dll", SetViewportOrgEx, 4) { return Prev(Arg(c, 3), 0); }
HLE("gdi32.dll", OffsetViewportOrgEx, 4) { return Prev(Arg(c, 3), 0); }
HLE("gdi32.dll", SetViewportExtEx, 4) { return Prev(Arg(c, 3), 1); }
HLE("gdi32.dll", ScaleViewportExtEx, 6) { return Prev(Arg(c, 5), 1); }
HLE("gdi32.dll", SetWindowExtEx, 4) { return Prev(Arg(c, 3), 1); }
HLE("gdi32.dll", ScaleWindowExtEx, 6) { return Prev(Arg(c, 5), 1); }
HLE("gdi32.dll", PtVisible, 3) { return 1; }
HLE("gdi32.dll", RectVisible, 2) { return 1; }
HLE("gdi32.dll", Escape, 5) { return 0; }  // no printer escapes
HLE("gdi32.dll", CreateBitmap, 5) { return 0x00E30000u; }

// The clip box of a window DC is its client area (SIMPLEREGION).
HLE("gdi32.dll", GetClipBox, 2) {
  int w = 640, h = 480;
  if (uint32_t hwnd = WindowForDc(Arg(c, 0))) ClientAreaSize(hwnd, &w, &h);
  PutRect(Arg(c, 1), {0, 0, w, h});
  return 2;
}

// ---- comdlg32, winspool, shell32 -------------------------------------------

// (lpszFile, lpszTitle, cbBuf): the name after the last separator.
HLE("comdlg32.dll", GetFileTitleA, 3) {
  std::string s = GStr(Arg(c, 0));
  const size_t cut = s.find_last_of("\\/:");
  if (cut != std::string::npos) s = s.substr(cut + 1);
  if (Arg(c, 2) < s.size() + 1) return s.size() + 1;
  PutStr(Arg(c, 1), s);
  return 0;
}

// No printers.
HLE("winspool.drv", OpenPrinterA, 3) { return 0; }
HLE("winspool.drv", ClosePrinter, 1) { return 1; }
HLE("winspool.drv", DocumentPropertiesA, 6) { return 0xFFFFFFFF; }

// (hwnd, lpOperation, lpFile, lpParameters, lpDirectory, nShowCmd): web
// links open in the host's browser; anything else is refused.
HLE("shell32.dll", ShellExecuteA, 6) {
  const std::string file = GStr(Arg(c, 2));
  if (file.rfind("http://", 0) == 0 || file.rfind("https://", 0) == 0 ||
      file.rfind("mailto:", 0) == 0) {
    if (SDL_OpenURL(file.c_str())) return 42;
  }
  WarnF("ShellExecuteA(%s): not supported\n", file.c_str());
  return 2;  // ERROR_FILE_NOT_FOUND
}

// SHFILEOPSTRUCTA: hwnd, wFunc, pFrom, pTo, fFlags... FO_DELETE (3) of
// files is done; the other operations are refused.
HLE("shell32.dll", SHFileOperationA, 1) {
  const uint32_t op = Rd32(Arg(c, 0) + 4);
  if (op != 3) {
    WarnF("SHFileOperationA: operation %u not supported\n", op);
    return 0x78;  // DE_ACCESSDENIEDSRC
  }
  // pFrom is a double-NUL-terminated list.
  for (uint32_t p = Rd32(Arg(c, 0) + 8); Rd8(p);) {
    const std::string f = GStr(p);
    std::remove(HostPath(f, PathAccess::kWrite).c_str());
    p += uint32_t(f.size()) + 1;
  }
  return 0;
}

}  // namespace
}  // namespace recomp::hle
