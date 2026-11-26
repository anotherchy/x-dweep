#pragma once
// GDI text on DirectDraw surfaces: IDirectDrawSurface::GetDC hands the
// game a device context over the surface's locked pixels, and the GDI
// text calls (TextOutA, ExtTextOutA, DrawTextA) rasterise into them with
// the host's fonts (gdi_text.cpp).

#include <cstdint>

namespace recomp::gdi {

// Locked surface pixels in guest memory, RGB with the given channel masks
// (16 or 32 bits per pixel).
struct Bitmap {
  uint32_t mem = 0, pitch = 0;
  int w = 0, h = 0;
  uint32_t bpp = 0, rmask = 0, gmask = 0, bmask = 0;
};

// A new HDC that draws into `b`, and its end (ReleaseDC).
uint32_t CreateSurfaceDc(const Bitmap& b);
void ReleaseSurfaceDc(uint32_t hdc);

}  // namespace recomp::gdi
