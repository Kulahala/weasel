#include "../include/WeaselQuotePair.h"

#include <iostream>
#include <string>

using weasel::QuoteKey;

int main() {
  int failures = 0;
  const auto check = [&failures](bool passed, const char* name) {
    if (!passed) {
      std::cerr << name << '\n';
      ++failures;
    }
  };
  const auto pair = [&check](QuoteKey key, const wchar_t* input,
                             const wchar_t* expected, const char* name) {
    std::wstring text(input);
    wchar_t close = 0;
    check(weasel::PrepareQuotePair(key, text, close) && text == expected &&
              text.back() == close,
          name);
  };
  const auto unchanged = [&check](QuoteKey key, const wchar_t* input,
                                  const char* name) {
    std::wstring text(input);
    wchar_t close = 0;
    check(!weasel::PrepareQuotePair(key, text, close) && text == input &&
              close == 0,
          name);
  };
  check(weasel::IdentifyQuoteKey('\'') == QuoteKey::Single, "single key");
  check(weasel::IdentifyQuoteKey('"') == QuoteKey::Double, "double key");
  check(weasel::IdentifyQuoteKey('a') == QuoteKey::None, "other key");
  pair(QuoteKey::Single, L"\u2018", L"\u2018\u2019", "single opening");
  pair(QuoteKey::Single, L"\u2019", L"\u2018\u2019", "single alternating");
  pair(QuoteKey::Double, L"\u201c", L"\u201c\u201d", "double opening");
  pair(QuoteKey::Double, L"\u201d", L"\u201c\u201d", "double alternating");
  pair(QuoteKey::Single, L"\u2018\u2019", L"\u2018\u2019", "legacy single");
  pair(QuoteKey::Double, L"\u201c\u201d", L"\u201c\u201d", "legacy double");
  unchanged(QuoteKey::None, L"\u201c",
            "candidate selection is not a quote key");
  unchanged(QuoteKey::Single, L"", "pending pinyin must not insert quotes");
  unchanged(QuoteKey::Single, L"xi'an", "pinyin separator");
  unchanged(QuoteKey::Single, L"'", "ASCII apostrophe");
  unchanged(QuoteKey::Double, L"\"", "ASCII double quote");
  unchanged(QuoteKey::Double, L"\u4f60\u201c", "do not rewrite a mixed commit");
  unchanged(QuoteKey::Single, L"\u201c", "different quote family");
  unchanged(QuoteKey::Double, L"\u201c\u2018", "not a prepaired commit");
  return failures != 0;
}
