#pragma once

#include <windows.h>
#include <tlhelp32.h>

#include <memory>
#include <string>
#include <vector>

namespace weasel_update {

template <class Options>
bool IsGameModeEnabled(const Options& options) {
  const auto setting = options.find("game_mode");
  return setting != options.end() && setting->second;
}

inline bool IsGameProcessRunning(const std::vector<std::wstring>& game_names) {
  if (game_names.empty())
    return false;

  // If the process snapshot fails unexpectedly, retry rather than opening an
  // update window in a game we were unable to see.
  DWORD our_session = 0;
  if (!::ProcessIdToSessionId(::GetCurrentProcessId(), &our_session))
    return true;
  const auto snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE)
    return true;
  const std::unique_ptr<void, decltype(&::CloseHandle)> handle(snapshot,
                                                               ::CloseHandle);
  PROCESSENTRY32W entry = {};
  entry.dwSize = sizeof(entry);
  if (!::Process32FirstW(handle.get(), &entry))
    return ::GetLastError() != ERROR_NO_MORE_FILES;
  do {
    for (const auto& name : game_names) {
      if (::CompareStringOrdinal(entry.szExeFile, -1, name.c_str(), -1, TRUE) !=
          CSTR_EQUAL)
        continue;
      DWORD session = 0;
      if (::ProcessIdToSessionId(entry.th32ProcessID, &session) &&
          session == our_session)
        return true;
      break;
    }
  } while (::Process32NextW(handle.get(), &entry));
  return ::GetLastError() != ERROR_NO_MORE_FILES;
}

using AutomaticUpdateDeferralCallback = int(__cdecl*)();
using SetAutomaticUpdateDeferral =
    void(__cdecl*)(AutomaticUpdateDeferralCallback);

inline SetAutomaticUpdateDeferral ResolveAutomaticUpdateDeferral(
    HMODULE module) {
  // Official/unpatched WinSparkle versions still load with the existing ABI.
  if (!module)
    return nullptr;
  auto setter =
      ::GetProcAddress(module, "weasel_set_automatic_update_deferral");
#if defined(_M_IX86)
  if (!setter)
    setter = ::GetProcAddress(module, "_weasel_set_automatic_update_deferral");
#endif
#ifdef _MSC_VER
#pragma warning(suppress : 4191)  // GetProcAddress returns a generic pointer.
#endif
  return reinterpret_cast<SetAutomaticUpdateDeferral>(setter);
}

}  // namespace weasel_update
