#pragma once

#include <windows.h>

namespace weasel_update {

// Private ABI shared by the Weasel host and its bundled WinSparkle DLL.
enum class PassiveOutcome : int { Available = 1, Latest = 2, Error = 3 };
enum class PassiveOrigin : int { Periodic = 1, Manual = 2 };

// Worker-thread callback. The version is borrowed; it is null for Latest/Error.
using PassiveResultCallback = void(__cdecl*)(PassiveOutcome,
                                             PassiveOrigin,
                                             const char* utf8_version);
using SetPassiveResultCallback = void(__cdecl*)(PassiveResultCallback);
// Returns 1 if a check was started, 0 if unavailable or startup failed.
// A zero result causes no callback; callers can report the failure immediately.
using StartPassiveCheck = int(__cdecl*)();

inline SetPassiveResultCallback ResolvePassiveResultCallbackSetter(
    HMODULE module) {
  if (!module)
    return nullptr;
  auto setter =
      ::GetProcAddress(module, "weasel_set_update_result_callback_v1");
#if defined(_M_IX86)
  if (!setter)
    setter = ::GetProcAddress(module, "_weasel_set_update_result_callback_v1");
#endif
#ifdef _MSC_VER
#pragma warning(suppress : 4191)  // GetProcAddress returns a generic pointer.
#endif
  return reinterpret_cast<SetPassiveResultCallback>(setter);
}

inline StartPassiveCheck ResolvePassiveCheckStarter(HMODULE module) {
  if (!module)
    return nullptr;
  auto starter = ::GetProcAddress(module, "weasel_check_update_passive_v1");
#if defined(_M_IX86)
  if (!starter)
    starter = ::GetProcAddress(module, "_weasel_check_update_passive_v1");
#endif
#ifdef _MSC_VER
#pragma warning(suppress : 4191)  // GetProcAddress returns a generic pointer.
#endif
  return reinterpret_cast<StartPassiveCheck>(starter);
}

}  // namespace weasel_update
