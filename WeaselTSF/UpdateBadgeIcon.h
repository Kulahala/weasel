#pragma once
#include <WeaselLanguageBarUpdateStatus.h>
#include <algorithm>
#include <cstdint>

namespace weasel::update_status {

// Draw the original on black and white to preserve transparency even for
// legacy mask-only icons. The caller still owns the original handle.
inline HICON AddBadge(HICON original, Badge badge, int width, int height) {
  if (badge == Badge::kNone || width < 12 || height < 12 || width > 128 ||
      height > 128)
    return nullptr;
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  HDC dc = CreateCompatibleDC(nullptr);
  if (!dc)
    return nullptr;
  void* bits = nullptr;
  HBITMAP color =
      CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!color) {
    DeleteDC(dc);
    return nullptr;
  }
  const auto previous = SelectObject(dc, color);
  auto* pixels = static_cast<std::uint32_t*>(bits);
  const int count = width * height;
  std::uint32_t black[128 * 128];
  bool drawn =
      PatBlt(dc, 0, 0, width, height, BLACKNESS) &&
      DrawIconEx(dc, 0, 0, original, width, height, 0, nullptr, DI_NORMAL);
  GdiFlush();
  if (drawn)
    std::copy_n(pixels, count, black);
  drawn = drawn && PatBlt(dc, 0, 0, width, height, WHITENESS) &&
          DrawIconEx(dc, 0, 0, original, width, height, 0, nullptr, DI_NORMAL);
  GdiFlush();
  HICON result = nullptr;
  if (drawn) {
    const int scale = (std::max)(1, (std::min)(width, height) / 16);
    const int left = width - 6 * scale;
    const int top = height - 8 * scale;
    const std::uint32_t fill =
        badge == Badge::kProgram ? 0xffb71c2cu : 0xff125db0u;
    // AND mask is bottom-up; each monochrome scan line is word-aligned.
    BYTE mask_bits[128 * 16]{};
    const int stride = ((width + 15) / 16) * 2;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const int i = y * width + x;
        const int white_blue = pixels[i] & 255;
        const int black_blue = black[i] & 255;
        const int alpha = 255 - std::clamp(white_blue - black_blue, 0, 255);
        pixels[i] = (black[i] & 0x00ffffffu) |
                    (static_cast<std::uint32_t>(alpha) << 24);
        if (x >= left && y >= top) {
          const int bx = (x - left) / scale, by = (y - top) / scale;
          const bool corner = (bx == 0 || bx == 5) && (by == 0 || by == 7);
          if (!corner) {
            const bool glyph =
                (bx == 2 || bx == 3) && ((by >= 1 && by <= 4) || by == 6);
            pixels[i] = glyph ? 0xffffffffu : fill;
          }
        }
        if ((pixels[i] >> 24) == 0)
          mask_bits[(height - 1 - y) * stride + x / 8] |= 0x80 >> (x % 8);
      }
    }
    SelectObject(dc, previous);
    if (const auto mask = CreateBitmap(width, height, 1, 1, mask_bits)) {
      ICONINFO icon{TRUE, 0, 0, mask, color};
      result = CreateIconIndirect(&icon);
      DeleteObject(mask);
    }
  } else {
    SelectObject(dc, previous);
  }
  DeleteObject(color);
  DeleteDC(dc);
  return result;
}

}  // namespace weasel::update_status
