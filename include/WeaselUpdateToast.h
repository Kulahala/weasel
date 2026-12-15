#pragma once

#include "WeaselUpdateToastIdentity.h"

#include <string>

namespace weasel::update_toast {

enum class CheckResult { kUpdateAvailable, kUpToDate, kFailed };
enum class CheckOrigin { kAutomatic, kManual };
enum class Delivery { kSkipped, kUnavailable, kDisabled, kSubmitted };

constexpr bool NeedsManualFallback(CheckOrigin origin, Delivery delivery) {
  return origin == CheckOrigin::kManual &&
         (delivery == Delivery::kUnavailable ||
          delivery == Delivery::kDisabled);
}
struct NoticePlan {
  bool submit;
  // A user-initiated check should retain its result in an existing non-modal
  // surface even when the toast subsystem accepted the message. Windows may
  // still suppress its banner or hide the notification.
  bool retain_manual_status;
};

constexpr NoticePlan PlanNotice(CheckOrigin origin, CheckResult result) {
  const bool manual = origin == CheckOrigin::kManual;
  return {manual || result == CheckResult::kUpdateAvailable, manual};
}

inline constexpr wchar_t kUpdateAvailableTitle[] =
    L"\u5c0f\u72fc\u6beb\u6709\u65b0\u7248\u672c";  // 小狼毫有新版本
inline constexpr wchar_t kUpToDateTitle[] =
    L"\u5c0f\u72fc\u6beb\u5df2\u662f\u6700\u65b0\u7248";  // 小狼毫已是最新版
inline constexpr wchar_t kFailedTitle[] =
    L"\u5c0f\u72fc\u6beb\u66f4\u65b0\u68c0\u67e5\u5931\u8d25";  // 小狼毫更新检查失败
inline constexpr wchar_t kViewUpdate[] =
    L"\u67e5\u770b\u66f4\u65b0";  // 查看更新

inline const wchar_t* TitleFor(CheckResult result) {
  switch (result) {
    case CheckResult::kUpdateAvailable:
      return kUpdateAvailableTitle;
    case CheckResult::kUpToDate:
      return kUpToDateTitle;
    case CheckResult::kFailed:
      return kFailedTitle;
  }
  return kFailedTitle;
}

inline std::wstring BuildUpdateToastXml(CheckResult result) {
  // All interpolated text comes from fixed literals without XML
  // metacharacters. Treat the activation identifier as a token, not a URL.
  std::wstring xml = L"<toast activationType=\"foreground\" launch=\"";
  xml += sender::kActivation;
  xml += L"\"><visual><binding template=\"ToastGeneric\"><text>";
  xml += TitleFor(result);
  xml += L"</text></binding></visual>";
  if (result == CheckResult::kUpdateAvailable) {
    xml += L"<actions><action activationType=\"foreground\" content=\"";
    xml += kViewUpdate;
    xml += L"\" arguments=\"";
    xml += sender::kActivation;
    xml +=
        L"\"/><action activationType=\"foreground\" content=\""
        L"\u4e0b\u8f7d\u6b63\u5f0f\u7248\u66f4\u65b0\" arguments=\"";
    xml += sender::kDownloadActivation;
    xml += L"\"/></actions>";
  }
  xml += L"</toast>";
  return xml;
}

}  // namespace weasel::update_toast

#include <roapi.h>
#include <windows.data.xml.dom.h>
#include <windows.ui.notifications.h>
#include <winstring.h>
#include <wrl/client.h>

#include <cstring>
#include <cwchar>
#include <limits>

namespace weasel::update_toast {
namespace detail {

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
    get_factory =
        Lookup<decltype(get_factory)>(module_, "RoGetActivationFactory");
    activate = Lookup<decltype(activate)>(module_, "RoActivateInstance");
    make_string = Lookup<decltype(make_string)>(module_, "WindowsCreateString");
    free_string = Lookup<decltype(free_string)>(module_, "WindowsDeleteString");

    if (initialize_ && uninitialize_ && get_factory && activate &&
        make_string && free_string) {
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
    if (size <= (std::numeric_limits<UINT32>::max)())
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
bool GetFactory(const WinRt& runtime,
                const wchar_t* runtime_class,
                ComPtr<T>& result) {
  const WinString id(runtime, runtime_class);
  return id.ok() && SUCCEEDED(runtime.get_factory(
                        id.get(), IID_PPV_ARGS(result.GetAddressOf())));
}

}  // namespace detail

// Call on a non-elevated worker without an incompatible COM apartment.
// Native acceptance does not imply Windows showed a banner; retain a user's
// manual result in an existing non-modal status surface even after success.
inline Delivery SubmitUpdateToast(CheckOrigin origin,
                                  CheckResult result,
                                  bool identity_ready,
                                  const char** stage = nullptr) {
  const auto report = [stage](Delivery delivery, const char* name) {
    if (stage)
      *stage = name;
    return delivery;
  };
  if (!PlanNotice(origin, result).submit)
    return report(Delivery::kSkipped, "not-needed");
  if (!identity_ready)
    return report(Delivery::kUnavailable, "identity-not-ready");

  using namespace detail;
  const WinRt runtime;
  if (!runtime.ready())
    return report(Delivery::kUnavailable, "winrt-initialize");
  if (!sender::IdentityReadyFor(sender::SiblingDeployerPath()))
    return report(Delivery::kUnavailable, "identity-validation");

  ComPtr<IToastNotificationManagerStatics> manager;
  if (!GetFactory(runtime, L"Windows.UI.Notifications.ToastNotificationManager",
                  manager)) {
    return report(Delivery::kUnavailable, "manager-factory");
  }

  const WinString app_id(runtime, sender::kAppId);
  ComPtr<IToastNotifier> notifier;
  if (!app_id.ok() || FAILED(manager->CreateToastNotifierWithId(
                          app_id.get(), notifier.GetAddressOf()))) {
    return report(Delivery::kUnavailable, "create-notifier");
  }

  NotificationSetting setting = NotificationSetting_Enabled;
  if (FAILED(notifier->get_Setting(&setting)))
    return report(Delivery::kUnavailable, "query-settings");
  if (setting != NotificationSetting_Enabled)
    return report(Delivery::kDisabled, "windows-notifications-disabled");

  const WinString xml_class(runtime, L"Windows.Data.Xml.Dom.XmlDocument");
  ComPtr<IInspectable> object;
  ComPtr<IXmlDocument> document;
  ComPtr<IXmlDocumentIO> document_io;
  if (!xml_class.ok() ||
      FAILED(runtime.activate(xml_class.get(), object.GetAddressOf())) ||
      FAILED(object.As(&document)) || FAILED(object.As(&document_io))) {
    return report(Delivery::kUnavailable, "create-xml");
  }

  const std::wstring xml = BuildUpdateToastXml(result);
  const WinString payload(runtime, xml.c_str());
  if (!payload.ok() || FAILED(document_io->LoadXml(payload.get())))
    return report(Delivery::kUnavailable, "load-xml");

  ComPtr<IToastNotificationFactory> factory;
  ComPtr<IToastNotification> toast;
  if (!GetFactory(runtime, L"Windows.UI.Notifications.ToastNotification",
                  factory) ||
      FAILED(factory->CreateToastNotification(document.Get(),
                                              toast.GetAddressOf()))) {
    return report(Delivery::kUnavailable, "create-toast");
  }
  if (FAILED(notifier->Show(toast.Get())))
    return report(Delivery::kUnavailable, "show-toast");

  return report(Delivery::kSubmitted, "submitted");
}

}  // namespace weasel::update_toast
