// gdi32 fonts, device context text state, and text output; user32
// DrawTextA. Text goes into DirectDraw surface DCs (gdi_text.h); other
// DCs (windows, the screen) keep the state and draw nothing, since the
// games draw their windows with DirectDraw.
//
// Glyphs come from the host's fonts (CoreText on macOS; elsewhere no text
// is drawn but metrics are still answered). They are drawn without
// antialiasing, as GDI drew them in that era: games often draw text on a
// colour-keyed surface, where blended edge pixels would show as a fringe.

#include "runtime/hle/gdi_text.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "runtime/hle/codepage.h"
#include "runtime/hle/hle.h"
#include "runtime/log.h"

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#endif

namespace recomp {
namespace {

// LOGFONTA, 60 bytes.
struct LogFont {
  int32_t height, width, escapement, orientation, weight;
  uint8_t italic, underline, strikeout, charset, out_precision, clip_precision, quality,
      pitch_and_family;
  char face[32];
};
static_assert(sizeof(LogFont) == 60);

struct Font {
  LogFont lf{};
  int ascent = 13, descent = 3;  // pixels: the cell is ascent + descent
  double ave_width = 7;
#if defined(__APPLE__)
  CTFontRef ct = nullptr;
#endif
};

struct Dc {
  uint32_t font = 0;  // 0: the system font
  uint32_t text_color = 0, bk_color = 0xFFFFFF;
  uint32_t bk_mode = 2;  // OPAQUE
  uint32_t align = 0;    // TA_LEFT | TA_TOP
  bool surface = false;
  gdi::Bitmap bmp;
};

std::recursive_mutex g_mu;
std::map<uint32_t, Font> g_fonts;
std::map<uint32_t, Dc> g_dcs;
uint32_t g_next_font = 0x00F80010, g_next_dc = 0x00D80010;
constexpr uint32_t kSystemFont = 0x00E0000D;  // GetStockObject(SYSTEM_FONT)

Dc& DcFor(uint32_t hdc) { return g_dcs[hdc]; }

void Realize(Font& f) {
  const LogFont& lf = f.lf;
  std::string face(lf.face, strnlen(lf.face, sizeof lf.face));
  if (face.empty()) face = "Arial";
#if defined(__APPLE__)
  CFStringRef name = CFStringCreateWithCString(nullptr, face.c_str(), kCFStringEncodingWindowsLatin1);
  CTFontRef base = CTFontCreateWithName(name, 100, nullptr);
  CFRelease(name);
  CTFontSymbolicTraits traits = 0;
  if (lf.weight >= 600) traits |= kCTFontBoldTrait;
  if (lf.italic) traits |= kCTFontItalicTrait;
  if (traits) {
    if (CTFontRef t = CTFontCreateCopyWithSymbolicTraits(base, 0, nullptr, traits, traits)) {
      CFRelease(base);
      base = t;
    }
  }
  // lfHeight < 0: the em height in pixels; > 0: the cell height (ascent +
  // descent); 0: a default 16 px cell.
  const double a100 = CTFontGetAscent(base), d100 = CTFontGetDescent(base);
  double size;
  if (lf.height < 0) size = -lf.height;
  else size = (lf.height ? lf.height : 16) * 100.0 / (a100 + d100);
  f.ct = CTFontCreateCopyWithAttributes(base, size, nullptr, nullptr);
  CFRelease(base);
  f.ascent = int(std::ceil(CTFontGetAscent(f.ct) - 0.25));
  f.descent = int(std::ceil(CTFontGetDescent(f.ct) - 0.25));
  if (lf.height > 0) f.descent = std::max(1, lf.height - f.ascent);
  UniChar x = 'x';
  CGGlyph g;
  CGSize adv{};
  if (CTFontGetGlyphsForCharacters(f.ct, &x, &g, 1))
    CTFontGetAdvancesForGlyphs(f.ct, kCTFontOrientationHorizontal, &g, &adv, 1);
  f.ave_width = adv.width > 0 ? adv.width : size / 2;
#else
  const int cell = lf.height < 0 ? -lf.height * 115 / 100 : (lf.height ? lf.height : 16);
  f.ascent = cell * 4 / 5;
  f.descent = cell - f.ascent;
  f.ave_width = cell * 0.45;
#endif
}

Font& FontOf(const Dc& dc) {
  auto it = g_fonts.find(dc.font);
  if (it != g_fonts.end()) return it->second;
  Font& sys = g_fonts[kSystemFont];
  if (!sys.lf.face[0]) {
    sys.lf.height = 16;
    sys.lf.weight = 700;
    std::strcpy(sys.lf.face, "Arial");
    Realize(sys);
  }
  return sys;
}

std::u16string Wide(const std::string& s) {
  return win32::MultiByteToUtf16(win32::AnsiCodePage(), reinterpret_cast<const uint8_t*>(s.data()),
                                 s.size());
}

// Width of a string in pixels.
int Measure(Font& f, const std::string& s) {
  if (s.empty()) return 0;
#if defined(__APPLE__)
  std::u16string w = Wide(s);
  CFStringRef str = CFStringCreateWithCharacters(nullptr, reinterpret_cast<const UniChar*>(w.data()),
                                                 CFIndex(w.size()));
  const void* keys[] = {kCTFontAttributeName};
  const void* vals[] = {f.ct};
  CFDictionaryRef attrs = CFDictionaryCreate(nullptr, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks,
                                             &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef as = CFAttributedStringCreate(nullptr, str, attrs);
  CTLineRef line = CTLineCreateWithAttributedString(as);
  const double width = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
  CFRelease(line);
  CFRelease(as);
  CFRelease(attrs);
  CFRelease(str);
  return int(std::lround(width));
#else
  return int(std::lround(f.ave_width * double(s.size())));
#endif
}

uint32_t Pack(const gdi::Bitmap& b, uint32_t colorref) {
  auto chan = [](uint32_t mask, uint32_t v8) -> uint32_t {
    if (!mask) return 0;
    const int shift = __builtin_ctz(mask), bits = __builtin_popcount(mask);
    return ((v8 >> (8 - std::min(bits, 8))) << shift) & mask;
  };
  return chan(b.rmask, colorref & 0xFF) | chan(b.gmask, (colorref >> 8) & 0xFF) |
         chan(b.bmask, (colorref >> 16) & 0xFF);
}

struct Clip {
  int l, t, r, b;
};

void PutPixel(const gdi::Bitmap& b, int x, int y, uint32_t px) {
  const uint32_t a = b.mem + uint32_t(y) * b.pitch;
  if (b.bpp == 16) Wr16(a + 2 * uint32_t(x), uint16_t(px));
  else if (b.bpp == 32) Wr32(a + 4 * uint32_t(x), px);
}

void FillRect(const Dc& dc, Clip r, const Clip& clip, uint32_t colorref) {
  if (!dc.surface) return;
  r = {std::max(r.l, clip.l), std::max(r.t, clip.t), std::min(r.r, clip.r), std::min(r.b, clip.b)};
  const uint32_t px = Pack(dc.bmp, colorref);
  for (int y = r.t; y < r.b; y++)
    for (int x = r.l; x < r.r; x++) PutPixel(dc.bmp, x, y, px);
}

// Draws one line with the cell's top left at (x, y).
void DrawLine(const Dc& dc, Font& f, int x, int y, const std::string& s, const Clip& clip) {
  if (!dc.surface || s.empty()) return;
#if defined(__APPLE__)
  const int w = Measure(f, s) + 4, h = f.ascent + f.descent;
  if (w <= 0 || h <= 0) return;
  std::vector<uint8_t> alpha(size_t(w) * size_t(h), 0);
  CGContextRef ctx = CGBitmapContextCreate(alpha.data(), size_t(w), size_t(h), 8, size_t(w), nullptr,
                                           kCGImageAlphaOnly);
  CGContextSetShouldAntialias(ctx, false);
  CGContextSetShouldSmoothFonts(ctx, false);
  std::u16string ws = Wide(s);
  CFStringRef str = CFStringCreateWithCharacters(nullptr, reinterpret_cast<const UniChar*>(ws.data()),
                                                 CFIndex(ws.size()));
  const void* keys[] = {kCTFontAttributeName};
  const void* vals[] = {f.ct};
  CFDictionaryRef attrs = CFDictionaryCreate(nullptr, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks,
                                             &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef as = CFAttributedStringCreate(nullptr, str, attrs);
  CTLineRef line = CTLineCreateWithAttributedString(as);
  // CoreGraphics' origin is the bottom left: the baseline is `descent` up.
  CGContextSetTextPosition(ctx, 0, f.descent);
  CTLineDraw(line, ctx);
  CFRelease(line);
  CFRelease(as);
  CFRelease(attrs);
  CFRelease(str);
  CGContextRelease(ctx);
  const uint32_t px = Pack(dc.bmp, dc.text_color);
  for (int row = 0; row < h; row++) {
    const int py = y + row;
    if (py < clip.t || py >= clip.b) continue;
    for (int col = 0; col < w; col++) {
      const int pxx = x + col;
      if (pxx < clip.l || pxx >= clip.r) continue;
      if (alpha[size_t(row) * size_t(w) + size_t(col)] >= 128) PutPixel(dc.bmp, pxx, py, px);
    }
  }
  if (f.lf.underline) {
    const int uy = y + f.ascent + 1;
    if (uy >= clip.t && uy < clip.b)
      for (int col = 0; col < w - 4; col++)
        if (x + col >= clip.l && x + col < clip.r) PutPixel(dc.bmp, x + col, uy, px);
  }
#endif
}

Clip SurfaceClip(const Dc& dc) {
  return dc.surface ? Clip{0, 0, dc.bmp.w, dc.bmp.h} : Clip{0, 0, 0, 0};
}

// TextOut / ExtTextOut: (x, y) is placed by the DC's text alignment.
void TextOutAt(Dc& dc, int x, int y, const std::string& s, const Clip& clip, const Clip* opaque) {
  Font& f = FontOf(dc);
  const int w = Measure(f, s), h = f.ascent + f.descent;
  switch (dc.align & 6) {
    case 2: x -= w; break;      // TA_RIGHT
    case 6: x -= w / 2; break;  // TA_CENTER
  }
  if ((dc.align & 24) == 24) y -= f.ascent;  // TA_BASELINE
  else if (dc.align & 8) y -= h;             // TA_BOTTOM
  if (opaque) FillRect(dc, *opaque, clip, dc.bk_color);
  else if (dc.bk_mode == 2) FillRect(dc, {x, y, x + w, y + h}, clip, dc.bk_color);
  DrawLine(dc, f, x, y, s, clip);
}

std::string Text(uint32_t va, int32_t n) {
  if (!va) return {};
  if (n < 0) return GStr(va);
  std::string s(size_t(n), '\0');
  for (int32_t i = 0; i < n; i++) s[size_t(i)] = char(Rd8(va + uint32_t(i)));
  return s;
}

Clip ReadRect(uint32_t p) {
  return {int32_t(Rd32(p)), int32_t(Rd32(p + 4)), int32_t(Rd32(p + 8)), int32_t(Rd32(p + 12))};
}

}  // namespace

uint32_t gdi::CreateSurfaceDc(const Bitmap& b) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  const uint32_t hdc = g_next_dc += 0x10;
  Dc& dc = g_dcs[hdc];
  dc.surface = true;
  dc.bmp = b;
  return hdc;
}

void gdi::ReleaseSurfaceDc(uint32_t hdc) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  g_dcs.erase(hdc);
}

namespace hle {
namespace {

HLE("gdi32.dll", CreateFontIndirectA, 1) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  const uint32_t h = g_next_font += 0x10;
  Font& f = g_fonts[h];
  std::memcpy(&f.lf, GPtr(Arg(c, 0)), sizeof f.lf);
  Realize(f);
  return h;
}

// (height, width, escapement, orientation, weight, italic, underline,
// strikeout, charset, out precision, clip precision, quality, pitch and
// family, face name)
HLE("gdi32.dll", CreateFontA, 14) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  const uint32_t h = g_next_font += 0x10;
  Font& f = g_fonts[h];
  f.lf.height = int32_t(Arg(c, 0));
  f.lf.width = int32_t(Arg(c, 1));
  f.lf.weight = int32_t(Arg(c, 4));
  f.lf.italic = uint8_t(Arg(c, 5));
  f.lf.underline = uint8_t(Arg(c, 6));
  f.lf.strikeout = uint8_t(Arg(c, 7));
  f.lf.charset = uint8_t(Arg(c, 8));
  if (Arg(c, 13)) std::strncpy(f.lf.face, GStr(Arg(c, 13)).c_str(), sizeof f.lf.face - 1);
  Realize(f);
  return h;
}

// (h, cbBuffer, lpvObject): fonts give their LOGFONT; other objects have
// no state here and read as zeros.
HLE("gdi32.dll", GetObjectA, 3) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  const uint32_t n = Arg(c, 1), p = Arg(c, 2);
  auto it = g_fonts.find(Arg(c, 0));
  if (it != g_fonts.end()) {
    if (!p) return sizeof(LogFont);
    const uint32_t k = std::min<uint32_t>(n, sizeof(LogFont));
    std::memcpy(GPtr(p), &it->second.lf, k);
    return k;
  }
  if (!p) return 24;
  for (uint32_t i = 0; i < n; i++) Wr8(p + i, 0);
  return n;
}

HLE("gdi32.dll", SelectObject, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  const uint32_t obj = Arg(c, 1);
  if (g_fonts.count(obj) || obj == kSystemFont || obj == 0x00E0000A || obj == 0x00E00011) {
    Dc& dc = DcFor(Arg(c, 0));
    const uint32_t old = dc.font ? dc.font : kSystemFont;
    dc.font = g_fonts.count(obj) ? obj : 0;
    return old;
  }
  return 0x00E00000u;
}

HLE("gdi32.dll", DeleteObject, 1) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  auto it = g_fonts.find(Arg(c, 0));
  if (it != g_fonts.end()) {
#if defined(__APPLE__)
    if (it->second.ct) CFRelease(it->second.ct);
#endif
    g_fonts.erase(it);
  }
  return 1;
}

HLE("gdi32.dll", DeleteDC, 1) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  g_dcs.erase(Arg(c, 0));
  return 1;
}

HLE("gdi32.dll", SetTextColor, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  const uint32_t old = dc.text_color;
  dc.text_color = Arg(c, 1) & 0xFFFFFF;
  return old;
}

HLE("gdi32.dll", SetBkColor, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  const uint32_t old = dc.bk_color;
  dc.bk_color = Arg(c, 1) & 0xFFFFFF;
  return old;
}

HLE("gdi32.dll", SetBkMode, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  const uint32_t old = dc.bk_mode;
  dc.bk_mode = Arg(c, 1);
  return old;
}

HLE("gdi32.dll", SetTextAlign, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  const uint32_t old = dc.align;
  dc.align = Arg(c, 1);
  return old;
}

// (hdc, x, y, lpString, c)
HLE("gdi32.dll", TextOutA, 5) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  TextOutAt(dc, int32_t(Arg(c, 1)), int32_t(Arg(c, 2)), Text(Arg(c, 3), int32_t(Arg(c, 4))),
            SurfaceClip(dc), nullptr);
  return 1;
}

// (hdc, x, y, options, lprect, lpString, c, lpDx): ETO_OPAQUE (2) fills
// the rectangle with the background colour, ETO_CLIPPED (4) clips to it.
HLE("gdi32.dll", ExtTextOutA, 8) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  const uint32_t opt = Arg(c, 3);
  Clip clip = SurfaceClip(dc);
  Clip rect{0, 0, 0, 0};
  const bool has_rect = Arg(c, 4) != 0;
  if (has_rect) rect = ReadRect(Arg(c, 4));
  if (has_rect && (opt & 4))
    clip = {std::max(clip.l, rect.l), std::max(clip.t, rect.t), std::min(clip.r, rect.r),
            std::min(clip.b, rect.b)};
  const bool opaque = has_rect && (opt & 2);
  TextOutAt(dc, int32_t(Arg(c, 1)), int32_t(Arg(c, 2)), Text(Arg(c, 5), int32_t(Arg(c, 6))), clip,
            opaque ? &rect : nullptr);
  return 1;
}

// TEXTMETRICA of the selected font.
HLE("gdi32.dll", GetTextMetricsA, 2) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Font& f = FontOf(DcFor(Arg(c, 0)));
  const uint32_t tm = Arg(c, 1);
  std::memset(GPtr(tm), 0, 56);
  Wr32(tm + 0, uint32_t(f.ascent + f.descent));
  Wr32(tm + 4, uint32_t(f.ascent));
  Wr32(tm + 8, uint32_t(f.descent));
  Wr32(tm + 20, uint32_t(std::lround(f.ave_width)));
  Wr32(tm + 24, uint32_t(std::lround(f.ave_width * 2)));
  Wr32(tm + 28, uint32_t(f.lf.weight ? f.lf.weight : 400));
  Wr32(tm + 40, 96);
  Wr32(tm + 44, 96);
  Wr8(tm + 48, 0x20);
  Wr8(tm + 49, 0xFF);
  Wr8(tm + 50, '?');
  Wr8(tm + 51, ' ');
  Wr8(tm + 52, f.lf.italic);
  Wr8(tm + 53, f.lf.underline);
  Wr8(tm + 54, f.lf.strikeout);
  Wr8(tm + 55, 0x26);
  return 1;
}

// (hdc, lpString, c, lpSize)
HLE("gdi32.dll", GetTextExtentPoint32A, 4) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Font& f = FontOf(DcFor(Arg(c, 0)));
  Wr32(Arg(c, 3), uint32_t(Measure(f, Text(Arg(c, 1), int32_t(Arg(c, 2))))));
  Wr32(Arg(c, 3) + 4, uint32_t(f.ascent + f.descent));
  return 1;
}

// DrawTextA(hdc, lpchText, cchText, lprc, format): returns the height of
// the text. DT_CENTER 1, DT_RIGHT 2, DT_VCENTER 4, DT_BOTTOM 8,
// DT_WORDBREAK 0x10, DT_SINGLELINE 0x20, DT_NOCLIP 0x100, DT_CALCRECT
// 0x400, DT_NOPREFIX 0x800.
HLE("user32.dll", DrawTextA, 5) {
  std::lock_guard<std::recursive_mutex> l(g_mu);
  Dc& dc = DcFor(Arg(c, 0));
  Font& f = FontOf(dc);
  const uint32_t fmt = Arg(c, 4);
  std::string s = Text(Arg(c, 1), int32_t(Arg(c, 2)));
  if (!(fmt & 0x800)) {  // & marks a mnemonic; && is a literal &
    std::string t;
    for (size_t i = 0; i < s.size(); i++) {
      if (s[i] == '&' && i + 1 < s.size()) i++;
      t += s[i];
    }
    s = t;
  }
  Clip rc = ReadRect(Arg(c, 3));
  const int line_h = f.ascent + f.descent;
  // Lines: hard breaks, then word wrap to the rectangle's width.
  std::vector<std::string> lines;
  auto add_para = [&](const std::string& para) {
    if (!(fmt & 0x10) || (fmt & 0x20)) {
      lines.push_back(para);
      return;
    }
    const int width = rc.r - rc.l;
    std::string cur;
    size_t i = 0;
    while (i < para.size()) {
      size_t j = para.find(' ', i);
      if (j == std::string::npos) j = para.size();
      const std::string word = para.substr(i, j - i);
      const std::string cand = cur.empty() ? word : cur + " " + word;
      if (!cur.empty() && Measure(f, cand) > width) {
        lines.push_back(cur);
        cur = word;
      } else {
        cur = cand;
      }
      i = j + 1;
    }
    lines.push_back(cur);
  };
  if (fmt & 0x20) {
    std::string one;
    for (char ch : s)
      if (ch != '\r' && ch != '\n') one += ch;
    add_para(one);
  } else {
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); i++) {
      if (i == s.size() || s[i] == '\n') {
        std::string para = s.substr(start, i - start);
        if (!para.empty() && para.back() == '\r') para.pop_back();
        add_para(para);
        start = i + 1;
      }
    }
  }
  const int total_h = line_h * int(lines.size());
  if (fmt & 0x400) {  // DT_CALCRECT: the extent, nothing drawn
    int w = 0;
    for (const auto& ln : lines) w = std::max(w, Measure(f, ln));
    Wr32(Arg(c, 3) + 8, uint32_t(rc.l + w));
    Wr32(Arg(c, 3) + 12, uint32_t(rc.t + total_h));
    return uint32_t(total_h);
  }
  int y = rc.t;
  if (fmt & 0x20) {
    if (fmt & 4) y = rc.t + (rc.b - rc.t - line_h) / 2;
    else if (fmt & 8) y = rc.b - line_h;
  }
  Clip clip = SurfaceClip(dc);
  if (!(fmt & 0x100))
    clip = {std::max(clip.l, rc.l), std::max(clip.t, rc.t), std::min(clip.r, rc.r),
            std::min(clip.b, rc.b)};
  for (const auto& ln : lines) {
    const int w = Measure(f, ln);
    int x = rc.l;
    if (fmt & 1) x = rc.l + (rc.r - rc.l - w) / 2;
    else if (fmt & 2) x = rc.r - w;
    if (dc.bk_mode == 2) FillRect(dc, {x, y, x + w, y + line_h}, clip, dc.bk_color);
    DrawLine(dc, f, x, y, ln, clip);
    y += line_h;
  }
  return uint32_t(total_h);
}

}  // namespace
}  // namespace hle
}  // namespace recomp
