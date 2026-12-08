#ifndef WEASEL_EMOJI_ARROW_LAYOUT_H_
#define WEASEL_EMOJI_ARROW_LAYOUT_H_

#include <dwrite.h>
#include <WeaselEmojiArrow.h>

namespace weasel {

inline void ApplyEmojiArrowFont(IDWriteTextLayout& layout,
                                std::wstring_view text) {
  ForEachEmojiArrow(text, [&](std::size_t start, std::size_t length) {
    const DWRITE_TEXT_RANGE range = {static_cast<UINT32>(start),
                                     static_cast<UINT32>(length)};
    // Override the two-code-unit cluster only. If the family is unavailable,
    // DirectWrite retains its existing system font fallback.
    layout.SetFontFamilyName(L"Segoe UI Emoji", range);
  });
}

}  // namespace weasel

#endif  // WEASEL_EMOJI_ARROW_LAYOUT_H_
