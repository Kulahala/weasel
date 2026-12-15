#include "stdafx.h"
#include "WeaselUpdateToastIdentityCommand.h"

#include <WeaselUpdateToastIdentity.h>
#include <notificationactivationcallback.h>
#include <shellapi.h>
#include <wrl/implements.h>

#include <memory>

namespace {

using namespace weasel::update_toast::sender;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

#if defined(__INotificationActivationCallback_INTERFACE_DEFINED__)
using NotificationActivationCallback = INotificationActivationCallback;
using NotificationUserInputData = NOTIFICATION_USER_INPUT_DATA;
#else
// Some SDKs hide the complete Win10 interface for the Win8.1 PCH target.
// Preserve that target; this locally declares only the COM ABI, without new
// static OS imports. Matches Microsoft's INotificationActivationCallback IDL
// (IUnknown vtable, then HRESULT STDMETHODCALLTYPE Activate).
struct NotificationUserInputData {
  LPCWSTR Key;
  LPCWSTR Value;
};
MIDL_INTERFACE("53e31837-6600-4a81-9395-75cffe746f94")
NotificationActivationCallback : public IUnknown {
 public:
  virtual HRESULT STDMETHODCALLTYPE Activate(
      LPCWSTR app_id, LPCWSTR args, const NotificationUserInputData* input,
      ULONG input_count) = 0;
};
#endif

bool Exists(const std::wstring& path) {
  return !path.empty() &&
         GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool RegistryAbsent(const std::wstring& deployer) {
  for (const REGSAM view : RegistryViews()) {
    if (VerifyRegistry(view, deployer) != Registration::kAbsent)
      return false;
  }
  return true;
}

void RemoveKeyIfEmpty(const wchar_t* path, REGSAM view) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | view, &key) !=
      ERROR_SUCCESS) {
    return;
  }
  DWORD subkeys = 0;
  DWORD values = 0;
  const LSTATUS queried =
      RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &subkeys, nullptr,
                       nullptr, &values, nullptr, nullptr, nullptr, nullptr);
  RegCloseKey(key);
  if (queried == ERROR_SUCCESS && subkeys == 0 && values == 0)
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, path, view, 0);
}

void RemoveOwnedRegistry(REGSAM view, const std::wstring& deployer) {
  if (VerifyRegistry(view, deployer) == Registration::kOwned) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kLocalServerKey, 0,
                      KEY_SET_VALUE | view, &key) == ERROR_SUCCESS) {
      RegDeleteValueW(key, nullptr);
      RegCloseKey(key);
    }
    RemoveKeyIfEmpty(kLocalServerKey, view);
    RemoveKeyIfEmpty(kClassKey, view);
  }
}

bool WriteRegistry(REGSAM view, const std::wstring& deployer) {
  HKEY key = nullptr;
  const LSTATUS opened = RegCreateKeyExW(
      HKEY_LOCAL_MACHINE, kLocalServerKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
      KEY_SET_VALUE | view, nullptr, &key, nullptr);
  if (opened != ERROR_SUCCESS)
    return false;
  const std::wstring command = LocalServerCommand(deployer);
  const LSTATUS written = RegSetValueExW(
      key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  return written == ERROR_SUCCESS;
}

bool SaveShortcut(const std::wstring& shortcut, const std::wstring& deployer) {
  ComPtr<IShellLinkW> link;
  ComPtr<IPropertyStore> properties;
  ComPtr<IPersistFile> file;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(link.GetAddressOf()))) ||
      FAILED(link->SetPath(deployer.c_str())) ||
      FAILED(link->SetArguments(kShortcutCommand)) ||
      FAILED(link.As(&properties)) || FAILED(link.As(&file))) {
    return false;
  }

  PROPVARIANT app_id = {};
  app_id.vt = VT_LPWSTR;
  app_id.pwszVal = const_cast<PWSTR>(kAppId);
  PROPVARIANT activator = {};
  activator.vt = VT_CLSID;
  activator.puuid = const_cast<CLSID*>(&kActivator);
  if (FAILED(properties->SetValue(kAppIdKey, app_id)) ||
      FAILED(properties->SetValue(kActivatorKey, activator)) ||
      FAILED(properties->Commit())) {
    return false;
  }

  return SUCCEEDED(file->Save(shortcut.c_str(), TRUE));
}

int RegisterSender() {
  const std::wstring deployer = InstalledModulePath();
  const std::wstring shortcut = SenderShortcutPath();
  if (deployer.empty() || shortcut.empty() || !Exists(deployer) ||
      !SamePath(deployer.c_str(), SiblingDeployerPath().c_str()))
    return 1;

  const bool had_shortcut = Exists(shortcut);
  if (had_shortcut && !HasOwnedShortcut(shortcut, deployer))
    return 1;  // Do not overwrite an existing independent shortcut.

  const auto views = RegistryViews();
  const auto first = VerifyRegistry(views[0], deployer);
  const auto second = VerifyRegistry(views[1], deployer);
  if (first == Registration::kForeign || second == Registration::kForeign)
    return 1;

  const bool wrote_first = first == Registration::kAbsent;
  const bool wrote_second = second == Registration::kAbsent;
  if ((wrote_first && !WriteRegistry(views[0], deployer)) ||
      (wrote_second && !WriteRegistry(views[1], deployer)) ||
      (!had_shortcut && !SaveShortcut(shortcut, deployer)) ||
      !IdentityReadyFor(deployer)) {
    if (!had_shortcut && HasOwnedShortcut(shortcut, deployer))
      DeleteFileW(shortcut.c_str());
    if (wrote_second)
      RemoveOwnedRegistry(views[1], deployer);
    if (wrote_first)
      RemoveOwnedRegistry(views[0], deployer);
    return 1;
  }

  SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, shortcut.c_str(), nullptr);
  return 0;
}

int UnregisterSender() {
  const std::wstring deployer = InstalledModulePath();
  const std::wstring shortcut = SenderShortcutPath();
  if (deployer.empty() || shortcut.empty())
    return 1;
  if (HasOwnedShortcut(shortcut, deployer)) {
    if (!DeleteFileW(shortcut.c_str()))
      return 1;
    SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW, shortcut.c_str(), nullptr);
  }
  for (const REGSAM view : RegistryViews())
    RemoveOwnedRegistry(view, deployer);
  return !HasOwnedShortcut(shortcut, deployer) && RegistryAbsent(deployer) ? 0
                                                                           : 1;
}

HRESULT OpenReleasePage() {
  const HINSTANCE process = ShellExecuteW(nullptr, L"open", kReleasePage,
                                          nullptr, nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<INT_PTR>(process) > 32 ? S_OK : E_FAIL;
}

struct ActivationState {
  HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  ~ActivationState() {
    if (finished)
      CloseHandle(finished);
  }
};

class Activator final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                                            NotificationActivationCallback> {
 public:
  explicit Activator(std::shared_ptr<ActivationState> state) : state_(state) {
    CoAddRefServerProcess();
  }
  ~Activator() {
    if (CoReleaseServerProcess() == 0)
      SetEvent(state_->finished);
  }

  IFACEMETHODIMP Activate(LPCWSTR app_id,
                          LPCWSTR args,
                          const NotificationUserInputData*,
                          ULONG input_count) override {
    if (IsExpectedDownloadActivation(app_id, args, input_count)) {
      const auto module = InstalledModulePath();
      const auto slash = module.find_last_of(L"\\/");
      if (slash == std::wstring::npos)
        return E_FAIL;
      const auto server = module.substr(0, slash + 1) + L"WeaselServer.exe";
      const HINSTANCE process =
          ShellExecuteW(nullptr, L"open", server.c_str(),
                        L"/download-stable-update", nullptr, SW_HIDE);
      return reinterpret_cast<INT_PTR>(process) > 32 ? S_OK : OpenReleasePage();
    }
    if (!IsExpectedActivation(app_id, args, input_count))
      return E_INVALIDARG;
    return OpenReleasePage();
  }

 private:
  std::shared_ptr<ActivationState> state_;
};

class ActivatorFactory final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
 public:
  explicit ActivatorFactory(std::shared_ptr<ActivationState> state)
      : state_(state) {}

  IFACEMETHODIMP CreateInstance(IUnknown* outer,
                                REFIID iid,
                                void** instance) override {
    if (!instance)
      return E_POINTER;
    *instance = nullptr;
    if (outer)
      return CLASS_E_NOAGGREGATION;
    const ComPtr<Activator> activator = Make<Activator>(state_);
    return activator ? activator.CopyTo(iid, instance) : E_OUTOFMEMORY;
  }
  IFACEMETHODIMP LockServer(BOOL lock) override {
    if (lock)
      CoAddRefServerProcess();
    else if (CoReleaseServerProcess() == 0)
      SetEvent(state_->finished);
    return S_OK;
  }

 private:
  std::shared_ptr<ActivationState> state_;
};

int RunActivationServer() {
  if (!IdentityReadyFor(InstalledModulePath()))
    return 1;
  // No UI, updater, Rime process start or installer work. COM activation is the
  // only callback accepted; the process exits after the callback or timeout.
  const auto state = std::make_shared<ActivationState>();
  if (!state->finished)
    return 1;
  const ComPtr<IClassFactory> factory = Make<ActivatorFactory>(state);
  if (!factory)
    return 1;
  DWORD cookie = 0;
  if (FAILED(CoRegisterClassObject(kActivator, factory.Get(),
                                   CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE,
                                   &cookie))) {
    return 1;
  }

  DWORD signalled = 0;
  const HRESULT result = CoWaitForMultipleHandles(
      COWAIT_DISPATCH_CALLS | COWAIT_DISPATCH_WINDOW_MESSAGES, 10000, 1,
      &state->finished, &signalled);
  CoRevokeClassObject(cookie);
  return SUCCEEDED(result) ? 0 : 1;
}

}  // namespace

bool IsUpdateToastIdentityCommand(std::wstring_view arg) {
  return arg == L"/register-update-toast" ||
         arg == L"/unregister-update-toast" || arg == L"/verify-update-toast" ||
         arg == kShortcutCommand || arg == L"-Embedding" ||
         arg == L"/Embedding";
}

int RunUpdateToastIdentityCommand(std::wstring_view arg) {
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(init))
    return 1;
  int result = 1;
  if (arg == L"/register-update-toast")
    result = RegisterSender();
  else if (arg == L"/unregister-update-toast")
    result = UnregisterSender();
  else if (arg == L"/verify-update-toast")
    result = IdentityReadyFor(InstalledModulePath()) ? 0 : 1;
  else if (arg == kShortcutCommand)
    result = SUCCEEDED(OpenReleasePage()) ? 0 : 1;
  else if (arg == L"-Embedding" || arg == L"/Embedding")
    result = RunActivationServer();
  CoUninitialize();
  return result;
}
