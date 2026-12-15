#pragma once

#include <windows.h>
#include <propidl.h>
#include <propsys.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <array>
#include <cwchar>
#include <string>
#include <string_view>

namespace weasel::update_toast::sender {

inline constexpr wchar_t kReleasePage[] =
    L"https://github.com/Kulahala/weasel/releases/latest";
inline constexpr wchar_t kAppId[] = L"Kulahala.Weasel.Update";
inline constexpr CLSID kActivator = {
    0x1e8fe4e6,
    0x2e33,
    0x40b9,
    {0xa6, 0x57, 0x59, 0xc9, 0x9c, 0x98, 0x3f, 0xa8}};
inline constexpr wchar_t kClassKey[] =
    L"SOFTWARE\\Classes\\CLSID\\{1E8FE4E6-2E33-40B9-A657-59C99C983FA8}";
inline constexpr wchar_t kLocalServerKey[] =
    L"SOFTWARE\\Classes\\CLSID\\{1E8FE4E6-2E33-40B9-A657-59C99C983FA8}"
    L"\\LocalServer32";
inline constexpr wchar_t kShortcutName[] =
    L"\u5c0f\u72fc\u6beb\u66f4\u65b0.lnk";
inline constexpr wchar_t kShortcutCommand[] = L"/view-update-toast";
inline constexpr wchar_t kActivation[] = L"view-update-v1";
inline constexpr wchar_t kDownloadActivation[] = L"download-stable-update-v1";

// System.AppUserModel.ID and System.AppUserModel.ToastActivatorCLSID.
inline constexpr PROPERTYKEY kAppIdKey = {
    {0x9f4c2855,
     0x9f79,
     0x4b39,
     {0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}},
    5};
inline constexpr PROPERTYKEY kActivatorKey = {
    {0x9f4c2855,
     0x9f79,
     0x4b39,
     {0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}},
    26};

inline std::wstring InstalledModulePath() {
  std::wstring path(32768, L'\0');
  const DWORD count =
      GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
  if (!count || count >= path.size())
    return {};
  path.resize(count);
  return path;
}

inline std::wstring SiblingDeployerPath() {
  const std::wstring module = InstalledModulePath();
  const auto slash = module.find_last_of(L"\\/");
  if (slash == std::wstring::npos)
    return {};
  return module.substr(0, slash + 1) + L"WeaselDeployer.exe";
}

inline std::wstring SenderShortcutPath() {
  PWSTR folder = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_CommonPrograms, KF_FLAG_DEFAULT,
                                  nullptr, &folder))) {
    return {};
  }
  std::wstring shortcut(folder);
  CoTaskMemFree(folder);
  shortcut += L"\\";
  shortcut += kShortcutName;
  return shortcut;
}

inline bool SamePath(const wchar_t* lhs, const wchar_t* rhs) {
  return CompareStringOrdinal(lhs, -1, rhs, -1, TRUE) == CSTR_EQUAL;
}

inline bool HasOwnedShortcut(const std::wstring& shortcut,
                             const std::wstring& deployer) {
  if (shortcut.empty() || deployer.empty())
    return false;

  using Microsoft::WRL::ComPtr;
  ComPtr<IShellLinkW> link;
  ComPtr<IPersistFile> file;
  ComPtr<IPropertyStore> store;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(link.GetAddressOf()))) ||
      FAILED(link.As(&file)) || FAILED(link.As(&store)) ||
      FAILED(file->Load(shortcut.c_str(), STGM_READ))) {
    return false;
  }

  std::wstring target(32768, L'\0');
  wchar_t args[128] = {};
  if (FAILED(link->GetPath(target.data(), static_cast<int>(target.size()),
                           nullptr, SLGP_RAWPATH)) ||
      !SamePath(target.c_str(), deployer.c_str()) ||
      FAILED(link->GetArguments(args, static_cast<int>(_countof(args)))) ||
      std::wstring_view(args) != kShortcutCommand) {
    return false;
  }

  PROPVARIANT app_id = {};
  PROPVARIANT activator = {};
  const bool matches = SUCCEEDED(store->GetValue(kAppIdKey, &app_id)) &&
                       app_id.vt == VT_LPWSTR && app_id.pwszVal &&
                       std::wstring_view(app_id.pwszVal) == kAppId &&
                       SUCCEEDED(store->GetValue(kActivatorKey, &activator)) &&
                       activator.vt == VT_CLSID && activator.puuid &&
                       IsEqualGUID(*activator.puuid, kActivator);
  PropVariantClear(&activator);
  PropVariantClear(&app_id);
  return matches;
}

inline std::array<REGSAM, 2> RegistryViews() {
  SYSTEM_INFO host = {};
  GetNativeSystemInfo(&host);
  const bool wow =
      host.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ||
      host.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
  return wow ? std::array<REGSAM, 2>{KEY_WOW64_64KEY, KEY_WOW64_32KEY}
             : std::array<REGSAM, 2>{0, 0};
}

inline std::wstring LocalServerCommand(const std::wstring& deployer) {
  return L"\"" + deployer + L"\"";
}

enum class Registration { kAbsent, kOwned, kForeign };

inline Registration VerifyRegistry(REGSAM view, const std::wstring& deployer) {
  HKEY key = nullptr;
  const LSTATUS opened = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kLocalServerKey, 0,
                                       KEY_QUERY_VALUE | view, &key);
  if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND)
    return Registration::kAbsent;
  if (opened != ERROR_SUCCESS)
    return Registration::kForeign;
  const std::wstring expected = LocalServerCommand(deployer);
  std::wstring actual(expected.size() + 1, L'\0');
  DWORD bytes = static_cast<DWORD>(actual.size() * sizeof(wchar_t));
  const LSTATUS queried = RegGetValueW(key, nullptr, nullptr, RRF_RT_REG_SZ,
                                       nullptr, actual.data(), &bytes);
  RegCloseKey(key);
  if (queried == ERROR_FILE_NOT_FOUND)
    return Registration::kAbsent;
  if (queried != ERROR_SUCCESS || bytes != actual.size() * sizeof(wchar_t) ||
      !SamePath(actual.c_str(), expected.c_str())) {
    return Registration::kForeign;
  }
  return Registration::kOwned;
}

inline bool IdentityReadyFor(const std::wstring& deployer) {
  if (deployer.empty())
    return false;
  for (const REGSAM view : RegistryViews()) {
    if (VerifyRegistry(view, deployer) != Registration::kOwned)
      return false;
  }
  return HasOwnedShortcut(SenderShortcutPath(), deployer);
}

inline bool IsExpectedDownloadActivation(const wchar_t* app_id,
                                         const wchar_t* args,
                                         ULONG user_input_count) {
  return app_id && args && user_input_count == 0 &&
         std::wstring_view(app_id) == kAppId &&
         std::wstring_view(args) == kDownloadActivation;
}

inline bool IsExpectedActivation(const wchar_t* app_id,
                                 const wchar_t* args,
                                 ULONG user_input_count) {
  return app_id && args && user_input_count == 0 &&
         std::wstring_view(app_id) == kAppId &&
         std::wstring_view(args) == kActivation;
}

}  // namespace weasel::update_toast::sender
