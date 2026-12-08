#include "../WeaselUI/EmojiArrowLayout.h"

#include <d2d1.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
void Check(bool ok, const char* context, HRESULT hr = S_OK) {
  if (ok)
    return;
  std::cerr << context << " (" << std::hex << hr << ")\n";
  std::exit(1);
}

void CheckHR(HRESULT hr, const char* context) {
  Check(SUCCEEDED(hr), context, hr);
}

struct Ink {
  bool visible = false;
  bool colored = false;
};

Ink Render(IDWriteFactory& write,
           IWICImagingFactory& wic,
           ID2D1Factory& draw,
           IDWriteTextFormat& text_format,
           std::wstring_view text,
           bool apply_override) {
  constexpr UINT size = 96;
  ComPtr<IWICBitmap> bitmap;
  CheckHR(wic.CreateBitmap(size, size, GUID_WICPixelFormat32bppPBGRA,
                           WICBitmapCacheOnLoad, &bitmap),
          "CreateBitmap");
  ComPtr<ID2D1RenderTarget> target;
  CheckHR(draw.CreateWicBitmapRenderTarget(
              bitmap.Get(),
              D2D1::RenderTargetProperties(
                  D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                  D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                    D2D1_ALPHA_MODE_PREMULTIPLIED)),
              &target),
          "CreateWicBitmapRenderTarget");
  target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

  ComPtr<IDWriteTextLayout> layout;
  CheckHR(write.CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                 &text_format, static_cast<float>(size),
                                 static_cast<float>(size), &layout),
          "CreateTextLayout");
  if (apply_override)
    weasel::ApplyEmojiArrowFont(*layout.Get(), text);

  ComPtr<ID2D1SolidColorBrush> brush;
  CheckHR(
      target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &brush),
      "CreateSolidColorBrush");
  target->BeginDraw();
  target->Clear(D2D1::ColorF(D2D1::ColorF::White));
  target->DrawTextLayout(D2D1::Point2F(8.0f, 8.0f), layout.Get(), brush.Get(),
                         D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
  CheckHR(target->EndDraw(), "EndDraw");
  target.Reset();

  std::vector<BYTE> pixels(size * size * 4);
  CheckHR(bitmap->CopyPixels(nullptr, size * 4,
                             static_cast<UINT>(pixels.size()), pixels.data()),
          "CopyPixels");
  Ink ink;
  for (std::size_t i = 0; i < pixels.size(); i += 4) {
    ink.visible |=
        pixels[i] < 248 || pixels[i + 1] < 248 || pixels[i + 2] < 248;
    ink.colored |= pixels[i] != pixels[i + 1] || pixels[i + 1] != pixels[i + 2];
  }
  return ink;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  CheckHR(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), "CoInitializeEx");
  {
    ComPtr<IDWriteFactory> write;
    CheckHR(DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(write.GetAddressOf())),
            "DWriteCreateFactory");
    ComPtr<IWICImagingFactory> wic;
    CheckHR(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                             CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)),
            "CoCreateInstance(WIC)");
    ComPtr<ID2D1Factory> draw;
    CheckHR(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                              draw.GetAddressOf()),
            "D2D1CreateFactory");
    ComPtr<IDWriteTextFormat> format;
    const auto* font = argc > 1 ? argv[1] : L"Segoe UI Symbol";
    CheckHR(write->CreateTextFormat(font, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                    DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, 42.0f, L"en-US",
                                    &format),
            "CreateTextFormat");
    auto render = [&](std::wstring_view s, bool override_font) {
      return Render(*write.Get(), *wic.Get(), *draw.Get(), *format.Get(), s,
                    override_font);
    };
    for (auto s :
         {L"\u2196", L"\u2197", L"\u2198", L"\u2199", L"\u2197\uFE0E"}) {
      auto ink = render(s, true);
      Check(ink.visible && !ink.colored, "plain arrow must stay monochrome");
    }
    for (auto s :
         {L"\u2196\uFE0F", L"\u2197\uFE0F", L"\u2198\uFE0F", L"\u2199\uFE0F"}) {
      auto ink = render(s, true);
      Check(ink.visible && ink.colored, "emoji arrow must render in color");
    }
    std::cout << "Emoji and plain arrow paint verified.\n";
  }
  CoUninitialize();
}
