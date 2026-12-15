#include "../WeaselTSF/UpdateBadgeIcon.h"
#include <cstdio>

using namespace weasel::update_status;

int main() {
  const auto source = LoadIconW(nullptr, IDI_APPLICATION);
  if (!source || AddBadge(source, Badge::kNone, 16, 16) ||
      AddBadge(source, Badge::kProgram, 8, 8))
    return 1;
  for (int size : {16, 24, 32, 48}) {
    for (auto badge : {Badge::kProgram, Badge::kDictionary}) {
      HICON icon = AddBadge(source, badge, size, size);
      HICON copy = icon ? CopyIcon(icon) : nullptr;
      ICONINFO info{};
      bool ok = copy && GetIconInfo(copy, &info);
      BITMAPINFO format{};
      format.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      format.bmiHeader.biPlanes = 1;
      format.bmiHeader.biBitCount = 32;
      format.bmiHeader.biWidth = size;
      format.bmiHeader.biHeight = -size;
      format.bmiHeader.biCompression = BI_RGB;
      std::uint32_t pixels[48 * 48]{};
      HDC dc = GetDC(nullptr);
      const int scale = size / 16;
      ok = ok && dc &&
           GetDIBits(dc, info.hbmColor, 0, size, pixels, &format,
                     DIB_RGB_COLORS) == size;
      const auto fill = badge == Badge::kProgram ? 0xffb71c2cu : 0xff125db0u;
      ok = ok && pixels[(size - 7 * scale) * size + size - 5 * scale] == fill &&
           pixels[(size - 7 * scale) * size + size - 4 * scale] == 0xffffffffu;
      if (dc)
        ReleaseDC(nullptr, dc);
      if (info.hbmMask)
        DeleteObject(info.hbmMask);
      if (info.hbmColor)
        DeleteObject(info.hbmColor);
      if (copy)
        DestroyIcon(copy);
      if (icon)
        DestroyIcon(icon);
      if (!ok)
        return 2;
    }
  }
  std::puts(
      "PASS red and blue overlay pixels and native icon copies at 16/24/32/48");
}
