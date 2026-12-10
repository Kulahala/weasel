// Isolated native Windows SDK adapter. It does not install a runtime or
// configure a sender identity and is not linked into any shipping process.
#include "WeaselUpdateToastPrototype.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <roapi.h>
#include <windows.data.xml.dom.h>
#include <windows.ui.notifications.h>
#include <winstring.h>
#include <wrl/client.h>

#include <cstring>
#include <cwchar>
#include <limits>

namespace weasel::update_toast {
namespace {

using ABI::Windows::Data::Xml::Dom::IXmlDocument;
using ABI::Windows::Data::Xml::Dom::IXmlDocumentIO;
using ABI::Windows::UI::Notifications::IToastNotification;
using ABI::Windows::UI::Notifications::IToastNotificationFactory;
using ABI::Windows::UI::Notifications::IToastNotificationManagerStatics;
using ABI::Windows::UI::Notifications::IToastNotifier;
using ABI::Windows::UI::Notifications::NotificationSetting;
using ABI::Windows::UI::Notifications::NotificationSetting_Enabled;
using Microsoft::WRL::ComPtr;

template <typename F>
F Lookup(HMODULE module, const char* name) {
  const FARPROC raw = GetProcAddress(module, name);
  F result = nullptr;
  static_assert(sizeof(result) == sizeof(raw));
  if (raw) {
    // GetProcAddress supplies the address for this documented SDK signature.
    // Copying the representation avoids unsafe-call warnings for FARPROC.
    std::memcpy(&result, &raw, sizeof(result));
  }
  return result;
}

class WinRt final {
 public:
  WinRt() {
    // Absolute system path; do not load a same-named DLL from the working
    // directory. Resolve lazily so an unavailable WinRT doesn't stop startup.
    wchar_t path[MAX_PATH + 16] = {};
    const UINT length =
        GetSystemDirectoryW(path, static_cast<UINT>(_countof(path)));
    constexpr wchar_t suffix[] = L"\\combase.dll";
    if (!length || length >= _countof(path) - _countof(suffix))
      return;
    std::memcpy(path + length, suffix, sizeof(suffix));
    module_ = LoadLibraryW(path);
    if (!module_)
      return;

    initialize_ = Lookup<decltype(initialize_)>(module_, "RoInitialize");
    uninitialize_ = Lookup<decltype(uninitialize_)>(module_, "RoUninitialize");
    get_factory = Lookup<decltype(get_factory)>(module_, "RoGetActivationFactory");
    activate = Lookup<decltype(activate)>(module_, "RoActivateInstance");
    make_string = Lookup<decltype(make_string)>(module_, "WindowsCreateString");
    free_string = Lookup<decltype(free_string)>(module_, "WindowsDeleteString");

    if (initialize_ && uninitialize_ && get_factory && activate && make_string &&
        free_string) {
      initialized_ = SUCCEEDED(initialize_(RO_INIT_MULTITHREADED));
    }
  }

  WinRt(const WinRt&) = delete;
  WinRt& operator=(const WinRt&) = delete;
  ~WinRt() {
    if (initialized_)
      uninitialize_();
    if (module_)
      FreeLibrary(module_);
  }

  bool ready() const { return initialized_; }

  decltype(&RoGetActivationFactory) get_factory = nullptr;
  decltype(&RoActivateInstance) activate = nullptr;
  decltype(&WindowsCreateString) make_string = nullptr;
  decltype(&WindowsDeleteString) free_string = nullptr;

 private:
  HMODULE module_ = nullptr;
  decltype(&RoInitialize) initialize_ = nullptr;
  decltype(&RoUninitialize) uninitialize_ = nullptr;
  bool initialized_ = false;
};

class WinString final {
 public:
  WinString(const WinRt& api, const wchar_t* value) : api_(api) {
    const std::size_t size = std::wcslen(value);
    // All adapter inputs are small fixed constants.
    if (size <= std::numeric_limits<UINT32>::max())
      result_ = api_.make_string(value, static_cast<UINT32>(size), &value_);
  }

  WinString(const WinString&) = delete;
  WinString& operator=(const WinString&) = delete;
  ~WinString() {
    if (value_)
      api_.free_string(value_);
  }

  bool ok() const { return SUCCEEDED(result_); }
  HSTRING get() const { return value_; }

 private:
  const WinRt& api_;
  HRESULT result_ = E_FAIL;
  HSTRING value_ = nullptr;
};

template <typename T>
bool GetFactory(const WinRt& runtime, const wchar_t* runtime_class,
                ComPtr<T>& result) {
  const WinString id(runtime, runtime_class);
  return id.ok() &&
         SUCCEEDED(runtime.get_factory(id.get(),
                                       IID_PPV_ARGS(result.GetAddressOf())));
}

}  // namespace

Delivery SubmitUpdateToast(CheckOrigin origin,
                           CheckResult result,
                           bool identity_ready) {
  if (!PlanNotice(origin, result).submit)
    return Delivery::kSkipped;
  if (!identity_ready)
    return Delivery::kUnavailable;

  const WinRt runtime;
  if (!runtime.ready())
    return Delivery::kUnavailable;

  ComPtr<IToastNotificationManagerStatics> manager;
  if (!GetFactory(runtime,
                  L"Windows.UI.Notifications.ToastNotificationManager",
                  manager)) {
    return Delivery::kUnavailable;
  }

  const WinString app_id(runtime, kAppUserModelId);
  ComPtr<IToastNotifier> notifier;
  if (!app_id.ok() ||
      FAILED(manager->CreateToastNotifierWithId(app_id.get(),
                                                 notifier.GetAddressOf()))) {
    return Delivery::kUnavailable;
  }

  NotificationSetting setting = NotificationSetting_Enabled;
  if (FAILED(notifier->get_Setting(&setting)))
    return Delivery::kUnavailable;
  if (setting != NotificationSetting_Enabled)
    return Delivery::kDisabled;

  const WinString xml_class(runtime, L"Windows.Data.Xml.Dom.XmlDocument");
  ComPtr<IInspectable> object;
  ComPtr<IXmlDocument> document;
  ComPtr<IXmlDocumentIO> document_io;
  if (!xml_class.ok() ||
      FAILED(runtime.activate(xml_class.get(), object.GetAddressOf())) ||
      FAILED(object.As(&document)) || FAILED(object.As(&document_io))) {
    return Delivery::kUnavailable;
  }

  const std::wstring xml = BuildUpdateToastXml(result);
  const WinString payload(runtime, xml.c_str());
  if (!payload.ok() || FAILED(document_io->LoadXml(payload.get())))
    return Delivery::kUnavailable;

  ComPtr<IToastNotificationFactory> factory;
  ComPtr<IToastNotification> toast;
  if (!GetFactory(runtime, L"Windows.UI.Notifications.ToastNotification",
                  factory) ||
      FAILED(factory->CreateToastNotification(document.Get(),
                                               toast.GetAddressOf())) ||
      FAILED(notifier->Show(toast.Get()))) {
    return Delivery::kUnavailable;
  }

  return Delivery::kSubmitted;
}

}  // namespace weasel::update_toast
