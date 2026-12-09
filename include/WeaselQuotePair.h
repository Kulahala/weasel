#pragma once

#include <string>

namespace weasel {

enum class QuoteKey { None, Single, Double };

inline QuoteKey IdentifyQuoteKey(unsigned int keycode) {
  if (keycode == '\'')
    return QuoteKey::Single;
  if (keycode == '"')
    return QuoteKey::Double;
  return QuoteKey::None;
}

// Only transform an isolated curly quote from that very quote key. Do not
// reinterpret a word/candidate containing quotes or ASCII punctuation.
inline bool PrepareQuotePair(QuoteKey key,
                             std::wstring& commit,
                             wchar_t& close) {
  if (key == QuoteKey::None || commit.empty() || commit.size() > 2)
    return false;

  const bool single = key == QuoteKey::Single;
  const wchar_t open = single ? L'\u2018' : L'\u201c';
  const wchar_t expected_close = single ? L'\u2019' : L'\u201d';
  if (commit.size() == 2) {
    // Compatibility with a Rime custom.yaml that already commits both quotes.
    if (commit[0] != open || commit[1] != expected_close)
      return false;
  } else {
    // Rime's built-in pair mapping alternates independently of TSF's
    // skip-close handling, so either half can start a new pair.
    if (commit[0] != open && commit[0] != expected_close)
      return false;
    commit[0] = open;
    commit.push_back(expected_close);
  }
  close = expected_close;
  return true;
}

}  // namespace weasel
