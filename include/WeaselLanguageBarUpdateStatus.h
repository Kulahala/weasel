#pragma once
#include <windows.h>

namespace weasel::update_status {

enum class State : unsigned {
  kNotChecked,
  kChecking,
  kAvailable,
  kLatest,
  kError,
};

inline constexpr wchar_t kRuntimeKey[] =
    L"Software\\Rime\\Weasel\\UpdateRuntime";
inline constexpr wchar_t kValue[] = L"LastResultV1";
inline constexpr wchar_t kDictionaryValue[] = L"DictionaryResultV1";
enum class Badge { kNone, kProgram, kDictionary };

constexpr Badge SelectBadge(State program, State dictionary) {
  if (program == State::kAvailable)
    return Badge::kProgram;
  if (dictionary == State::kAvailable)
    return Badge::kDictionary;
  return Badge::kNone;
}
inline constexpr ULONGLONG kCheckingTimeoutMs = 180000;
inline constexpr ULONGLONG kResultLifetimeMs = 86400000;
inline constexpr UINT kViewUpdateMenuId = 40019;
inline constexpr UINT kCheckDictionaryMenuId = 40021;
inline constexpr UINT kMigrateDictionaryMenuId = 40022;
inline constexpr wchar_t kReleasePage[] =
    L"https://github.com/Kulahala/weasel/releases/latest";

constexpr ULONGLONG Encode(State state, ULONGLONG tick) {
  return (tick << 8) | static_cast<unsigned>(state);
}

constexpr State Decode(ULONGLONG value, ULONGLONG now) {
  const auto tick = value >> 8;
  const auto code = value & 255;
  if (!code || code > static_cast<unsigned>(State::kError) || now < tick)
    return State::kNotChecked;
  const auto state = static_cast<State>(code);
  if (state == State::kChecking && now - tick >= kCheckingTimeoutMs)
    return State::kError;
  if (now - tick >= kResultLifetimeMs)
    return State::kNotChecked;
  return state;
}

// The server owns this volatile snapshot. The TSF menu can read it without
// waiting on the server or requiring a separate visible system-tray icon.
inline void Publish(State state, const wchar_t* value_name = kValue) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kRuntimeKey, 0, nullptr,
                      REG_OPTION_VOLATILE, KEY_SET_VALUE, nullptr, &key,
                      nullptr) != ERROR_SUCCESS)
    return;
  const ULONGLONG value = Encode(state, GetTickCount64());
  RegSetValueExW(key, value_name, 0, REG_QWORD,
                 reinterpret_cast<const BYTE*>(&value), sizeof(value));
  RegCloseKey(key);
}

inline State Read(const wchar_t* value_name = kValue) {
  ULONGLONG value = 0;
  DWORD size = sizeof(value);
  if (RegGetValueW(HKEY_CURRENT_USER, kRuntimeKey, value_name, RRF_RT_REG_QWORD,
                   nullptr, &value, &size) != ERROR_SUCCESS)
    return State::kNotChecked;
  return Decode(value, GetTickCount64());
}

inline Badge ReadBadge() {
  return SelectBadge(Read(), Read(kDictionaryValue));
}

inline const wchar_t* Label(State state, LANGID language) {
  const auto chinese = PRIMARYLANGID(language) == LANG_CHINESE;
  const auto traditional =
      chinese && SUBLANGID(language) == SUBLANG_CHINESE_TRADITIONAL;
  switch (state) {
    case State::kChecking:
      return traditional ? L"\u6b63\u5728\u6aa2\u67e5"
             : chinese   ? L"\u6b63\u5728\u68c0\u67e5"
                         : L"Checking";
    case State::kAvailable:
      return chinese ? L"\u6709\u65b0\u7248\u672c" : L"Update available";
    case State::kLatest:
      return chinese ? L"\u5df2\u662f\u6700\u65b0\u7248" : L"Up to date";
    case State::kError:
      return traditional ? L"\u6aa2\u67e5\u5931\u6557"
             : chinese   ? L"\u68c0\u67e5\u5931\u8d25"
                         : L"Check failed";
    default:
      return nullptr;
  }
}
}  // namespace weasel::update_status
