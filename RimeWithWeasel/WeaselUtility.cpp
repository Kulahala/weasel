#include "stdafx.h"
#include <filesystem>
#include <string>
#include <WeaselUtility.h>
#include <WeaselConstants.h>
#include "../WeaselDeployer/WeaselPublicDictionaryCore.h"
#include "../WeaselDeployer/WeaselPublicShadowMigration.h"
#pragma comment(lib, "bcrypt.lib")

fs::path WeaselUserDataPath() {
  WCHAR _path[MAX_PATH] = {0};
  const WCHAR KEY[] = L"Software\\Rime\\Weasel";
  HKEY hKey;
  LSTATUS ret = RegOpenKey(HKEY_CURRENT_USER, KEY, &hKey);
  if (ret == ERROR_SUCCESS) {
    DWORD len = sizeof(_path);
    DWORD type = 0;
    DWORD data = 0;
    ret =
        RegQueryValueEx(hKey, L"RimeUserDir", NULL, &type, (LPBYTE)_path, &len);
    RegCloseKey(hKey);
    if (ret == ERROR_SUCCESS && type == REG_SZ && _path[0]) {
      return fs::path(_path);
    }
  }
  // default location
  ExpandEnvironmentStringsW(L"%AppData%\\Rime", _path, _countof(_path));
  return fs::path(_path);
}

fs::path WeaselSharedDataPath() {
  wchar_t _path[MAX_PATH] = {0};
  GetModuleFileNameW(NULL, _path, _countof(_path));
  return fs::path(_path).remove_filename().append("data");
}

fs::path WeaselRimeSharedDataPath() {
  const auto installed = WeaselSharedDataPath();
  wchar_t local[MAX_PATH]{};
  const auto size =
      ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", local, _countof(local));
  if (!size || size > _countof(local) || !fs::path(local).is_absolute())
    return installed;
  const auto state =
      fs::path(local) / L"Rime" / L"Weasel" / L"PublicDictionary";
  return weasel::public_dictionary::ResolveGeneration(
      installed, WeaselUserDataPath(), state, WEASEL_PRODUCT_VERSION);
}

fs::path WeaselPublicShadowJournalRoot() {
  wchar_t local[MAX_PATH]{};
  const auto size =
      ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", local, _countof(local));
  if (!size || size > _countof(local) || !fs::path(local).is_absolute())
    return {};
  return fs::path(local) / L"Rime" / L"Weasel" / L"PublicShadowTransactions";
}

bool WeaselHasPendingPublicShadowTransaction() {
  try {
    const auto root = WeaselPublicShadowJournalRoot();
    return !root.empty() &&
           !weasel::public_dictionary::PendingShadowTransactions(
                root, WeaselUserDataPath())
                .empty();
  } catch (...) {
    return true;
  }
}

std::string GetCustomResource(const char* name, const char* type) {
  const HINSTANCE module = 0;  // main executable
  HRSRC hRes = FindResourceA(module, name, type);
  if (hRes) {
    HGLOBAL hData = LoadResource(module, hRes);
    if (hData) {
      const char* data = (const char*)::LockResource(hData);
      size_t size = ::SizeofResource(module, hRes);

      if (data && size) {
        if (data[size - 1] == '\0')  // null-terminated string
          size--;
        return std::string(data, size);
      }
    }
  }

  return std::string();
}
