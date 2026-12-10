// Isolated prototype; not yet wired into WeaselServer or its installer.
#pragma once

#include <string>

namespace weasel::update_toast {

enum class CheckResult { kUpdateAvailable, kUpToDate, kFailed };
enum class CheckOrigin { kAutomatic, kManual };
enum class Delivery { kSkipped, kUnavailable, kDisabled, kSubmitted };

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

// Never derive a launch URL from the update feed, current executable path or
// local files. This address opens a release page, not an installer.
inline constexpr wchar_t kReleasePage[] =
    L"https://github.com/Kulahala/weasel/releases/latest";
inline constexpr wchar_t kAppUserModelId[] = L"Kulahala.Weasel.Update";
inline constexpr wchar_t kToastActivatorClsid[] =
    L"{1E8FE4E6-2E33-40B9-A657-59C99C983FA8}";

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
  // metacharacters. Body clicks are protocol-only for the classic Win32
  // shortcut identity and do not execute any Weasel command.
  std::wstring xml = L"<toast activationType=\"protocol\" launch=\"";
  xml += kReleasePage;
  xml += L"\"><visual><binding template=\"ToastGeneric\"><text>";
  xml += TitleFor(result);
  xml += L"</text></binding></visual>";
  if (result == CheckResult::kUpdateAvailable) {
    xml += L"<actions><action activationType=\"protocol\" content=\"";
    xml += kViewUpdate;
    xml += L"\" arguments=\"";
    xml += kReleasePage;
    xml += L"\"/></actions>";
  }
  xml += L"</toast>";
  return xml;
}

#ifdef _WIN32
// Call on a worker thread without an incompatible COM apartment. No registry
// or shortcut writes, no browser launch, and no dialogs are performed here.
// kSubmitted means only that WinRT accepted the request, not that a banner
// appeared. identity_ready means the installer verified the sender shortcut.
Delivery SubmitUpdateToast(CheckOrigin origin,
                           CheckResult result,
                           bool identity_ready);
#endif

}  // namespace weasel::update_toast
