// Copyright (C) Weasel contributors
#ifndef WEASEL_EMOJI_ARROW_H_
#define WEASEL_EMOJI_ARROW_H_

#include <cstddef>
#include <string_view>

namespace weasel {

// Limit the override to arrow sequences with a valid emoji presentation
// selector. Leave plain arrows, text presentation and other emoji alone.
template <class Apply>
void ForEachEmojiArrow(std::wstring_view text, Apply&& apply) {
  for (std::size_t i = 0; i + 1 < text.size(); ++i) {
    if (text[i + 1] != L'\uFE0F')
      continue;
    switch (text[i]) {
      case L'\u2194':
      case L'\u2195':
      case L'\u2196':
      case L'\u2197':
      case L'\u2198':
      case L'\u2199':
      case L'\u21A9':
      case L'\u21AA':
      case L'\u27A1':
      case L'\u2934':
      case L'\u2935':
      case L'\u2B05':
      case L'\u2B06':
      case L'\u2B07':
        apply(i, 2);
        ++i;
        break;
    }
  }
}

}  // namespace weasel

#endif  // WEASEL_EMOJI_ARROW_H_
