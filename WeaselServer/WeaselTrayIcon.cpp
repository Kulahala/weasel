#include "stdafx.h"
#include "WeaselTrayIcon.h"
#include <atlstr.h>
#include <WeaselManualUpdatePolicy.h>

// nasty
#include <resource.h>

static UINT mode_icon[] = {IDI_ZH, IDI_ZH, IDI_EN, IDI_RELOAD};
static const WCHAR* mode_label[] = {NULL, /*L"中文"*/ NULL, /*L"西文"*/ NULL,
                                    L"Under maintenance"};

WeaselTrayIcon::WeaselTrayIcon(weasel::UI& ui)
    : m_style(ui.style()),
      m_status(ui.status()),
      m_mode(INITIAL),
      m_schema_zhung_icon(),
      m_schema_ascii_icon(),
      m_disabled(false) {}

bool WeaselTrayIcon::BeginUpdateCheck() {
  std::lock_guard<std::mutex> lock(m_update_status_mutex);
  if (m_update_status.load() == UpdateStatus::kChecking)
    return false;
  m_update_status.store(UpdateStatus::kChecking);
  weasel::update_status::Publish(UpdateStatus::kChecking);
  return true;
}

void WeaselTrayIcon::SetUpdateResult(weasel::update_toast::CheckResult result,
                                     bool is_manual) {
  using weasel::update_toast::CheckResult;
  const auto status = result == CheckResult::kUpdateAvailable
                          ? UpdateStatus::kAvailable
                      : result == CheckResult::kUpToDate ? UpdateStatus::kLatest
                                                         : UpdateStatus::kError;
  std::lock_guard<std::mutex> lock(m_update_status_mutex);
  // A simultaneous periodic check must not end a user-requested check.
  if (!is_manual && m_update_status.load() == UpdateStatus::kChecking)
    return;
  m_update_status.store(status);
  weasel::update_status::Publish(status);
}

void WeaselTrayIcon::CustomizeMenu(HMENU hMenu) {
  const bool chinese = PRIMARYLANGID(GetThreadUILanguage()) == LANG_CHINESE;
  const wchar_t* status = nullptr;
  const auto update_status = m_update_status.load();
  switch (update_status) {
    case UpdateStatus::kNotChecked:
      return;
    case UpdateStatus::kChecking:
      status = chinese ? L"\u6b63\u5728\u68c0\u67e5" : L"Checking";
      break;
    case UpdateStatus::kAvailable:
      status = chinese ? L"\u6709\u65b0\u7248\u672c" : L"Update available";
      break;
    case UpdateStatus::kLatest:
      status = chinese ? L"\u5df2\u662f\u6700\u65b0\u7248" : L"Up to date";
      break;
    case UpdateStatus::kError:
      status = chinese ? L"\u68c0\u67e5\u5931\u8d25" : L"Check failed";
      break;
  }
  // Find the owning popup explicitly; Win32 does not apply the same
  // recursive lookup rules to every menu operation.
  HMENU update_menu = nullptr;
  for (int i = 0; i < GetMenuItemCount(hMenu); ++i) {
    HMENU submenu = GetSubMenu(hMenu, i);
    if (submenu && GetMenuState(submenu, ID_WEASELTRAY_CHECKUPDATE,
                                MF_BYCOMMAND) != static_cast<UINT>(-1)) {
      update_menu = submenu;
      break;
    }
  }
  if (!update_menu)
    return;
  wchar_t label[96]{};
  if (status && GetMenuStringW(update_menu, ID_WEASELTRAY_CHECKUPDATE, label,
                               _countof(label), MF_BYCOMMAND)) {
    const std::wstring text = std::wstring(label) + L" (" + status + L")";
    ModifyMenuW(update_menu, ID_WEASELTRAY_CHECKUPDATE,
                MF_BYCOMMAND | MF_STRING, ID_WEASELTRAY_CHECKUPDATE,
                text.c_str());
    if (update_status == UpdateStatus::kAvailable) {
      InsertMenuW(update_menu, ID_WEASELTRAY_CHECKUPDATE,
                  MF_BYCOMMAND | MF_STRING,
                  weasel::manual_update::kDownloadUpdateMenuId,
                  chinese ? L"\u4e0b\u8f7d\u6b63\u5f0f\u7248\u66f4\u65b0"
                          : L"Download stable update");
      InsertMenuW(update_menu, ID_WEASELTRAY_CHECKUPDATE,
                  MF_BYCOMMAND | MF_STRING, kViewUpdateMenuId,
                  chinese ? L"\u67e5\u770b\u66f4\u65b0" : L"View update");
    }
  }
}

BOOL WeaselTrayIcon::Create(HWND hTargetWnd) {
  HMODULE hModule = GetModuleHandle(NULL);
  CIcon icon;
  icon.LoadIconW(IDI_ZH);
  BOOL bRet =
      CSystemTray::Create(hModule, NULL, WM_WEASEL_TRAY_NOTIFY,
                          get_weasel_ime_name().c_str(), icon, IDR_MENU_POPUP);
  if (hTargetWnd) {
    SetTargetWnd(hTargetWnd);
  }
  if (!m_style.display_tray_icon) {
    RemoveIcon();
  } else {
    AddIcon();
  }
  return bRet;
}

void WeaselTrayIcon::RequestRefresh() {
  std::lock_guard<std::mutex> lock(m_state_mutex);
  if (!m_refresh_enabled) {
    return;
  }
  m_pending_state = WeaselTrayIconState::From(m_style, m_status);
  if (m_refresh_pending) {
    return;
  }
  m_refresh_pending = true;
  if (!::PostMessage(GetTargetWnd(), WM_WEASEL_SERVICE_NOTIFY, 0, 0)) {
    m_refresh_pending = false;
  }
}

void WeaselTrayIcon::ApplyRefresh() {
  WeaselTrayIconState state;
  {
    std::lock_guard<std::mutex> lock(m_state_mutex);
    if (!m_refresh_pending || !m_refresh_enabled) {
      return;
    }
    state = m_pending_state;
    m_refresh_pending = false;
    m_refresh_in_progress = true;
  }
  Refresh(state);
  {
    std::lock_guard<std::mutex> lock(m_state_mutex);
    m_refresh_in_progress = false;
  }
  m_state_cv.notify_all();
}

void WeaselTrayIcon::DisableRefresh() {
  std::unique_lock<std::mutex> lock(m_state_mutex);
  m_refresh_enabled = false;
  m_refresh_pending = false;
  m_state_cv.wait(lock, [this] { return !m_refresh_in_progress; });
}

void WeaselTrayIcon::Refresh(const WeaselTrayIconState& state) {
  if (!state.display_tray_icon &&
      !state.disabled)  // display notification when deploying
  {
    if (m_mode != INITIAL) {
      RemoveIcon();
      m_mode = INITIAL;
    }
    m_disabled = false;
    return;
  }
  WeaselTrayMode mode = state.disabled     ? DISABLED
                        : state.ascii_mode ? ASCII
                                           : ZHUNG;
  /* change icon, when
          1,mode changed
          2,icon changed
          3,both m_schema_zhung_icon and state.current_zhung_icon empty(for
     initialize) 4,both m_schema_ascii_icon and state.current_ascii_icon
     empty(for initialize)
  */
  if (mode != m_mode || m_schema_zhung_icon != state.current_zhung_icon ||
      (m_schema_zhung_icon.empty() && state.current_zhung_icon.empty()) ||
      m_schema_ascii_icon != state.current_ascii_icon ||
      (m_schema_ascii_icon.empty() && state.current_ascii_icon.empty())) {
    ShowIcon();
    m_mode = mode;
    m_schema_zhung_icon = state.current_zhung_icon;
    m_schema_ascii_icon = state.current_ascii_icon;
    if (mode == ASCII) {
      if (m_schema_ascii_icon.empty())
        SetIcon(mode_icon[mode]);
      else
        SetIcon(m_schema_ascii_icon.c_str());
    } else if (mode == ZHUNG) {
      if (m_schema_zhung_icon.empty())
        SetIcon(mode_icon[mode]);
      else
        SetIcon(m_schema_zhung_icon.c_str());
    } else
      SetIcon(mode_icon[mode]);

    if (mode_label[mode] && m_disabled == false) {
      CString info;
      info.LoadStringW(IDS_STR_UNDER_MAINTENANCE);
      ShowBalloon(info, get_weasel_ime_name().c_str());
      m_disabled = true;
    }
    if (m_mode != DISABLED)
      m_disabled = false;
  } else if (!Visible()) {
    ShowIcon();
  }
}
