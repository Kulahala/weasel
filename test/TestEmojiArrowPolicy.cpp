#include "../include/WeaselEmojiArrow.h"

#include <cassert>
#include <utility>
#include <vector>

int main() {
  using Range = std::pair<std::size_t, std::size_t>;
  std::vector<Range> ranges;
  const std::wstring_view mixed =
      L"A\u2197 \u2197\uFE0F\u2198\uFE0E\u4E2D\u2B05\uFE0F\u2600\uFE0F";
  weasel::ForEachEmojiArrow(
      mixed, [&](auto start, auto size) { ranges.emplace_back(start, size); });
  assert((ranges == std::vector<Range>{{3, 2}, {8, 2}}));
  ranges.clear();
  weasel::ForEachEmojiArrow(L"\u2197", [&](auto start, auto size) {
    ranges.emplace_back(start, size);
  });
  assert(ranges.empty());
}
