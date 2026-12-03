#include "stdafx.h"
#include "WebDavSettingsDialog.h"
#include "Configurator.h"
#include "WeaselDeployer.h"
#include <WeaselUtility.h>
#include <sstream>

namespace {

std::wstring GetControlText(HWND hwnd) {
  const int len = ::GetWindowTextLengthW(hwnd);
  if (len <= 0)
    return L"";
  std::wstring buf(len + 1, L'\0');
  ::GetWindowTextW(hwnd, buf.data(), len + 1);
  buf.resize(wcslen(buf.c_str()));
  return buf;
}

std::wstring FormatIntervalLabel(DWORD hours, LANGID lang) {
  std::wostringstream oss;
  if (lang == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)) {
    oss << L"每 " << hours << L" 小时";
  } else if (lang == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL)) {
    oss << L"每 " << hours << L" 小時";
  } else {
    oss << L"Every " << hours << (hours == 1 ? L" hour" : L" hours");
  }
  return oss.str();
}

const wchar_t* RulesTooltipText(LANGID lang) {
  if (lang == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)) {
    return L"需要能够访问 GitHub (raw.githubusercontent.com)。开启后每 24 "
           L"小时静默拉取最新默认软件排除名单与括号配对表（用户在 "
           L"app_options 中的个人配置永远优先）；无法直连 GitHub "
           L"请保持关闭，不影响内置兜底规则使用。";
  }
  if (lang == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL)) {
    return L"需要能夠訪問 GitHub (raw.githubusercontent.com)。開啓後每 24 "
           L"小時靜默拉取最新默認軟件排除名單與括號配對表（用戶在 "
           L"app_options 中的個人配置永遠優先）；無法直連 GitHub "
           L"請保持關閉，不影響內置兜底規則使用。";
  }
  return L"Requires access to GitHub (raw.githubusercontent.com). Syncs "
         L"default excluded apps and bracket pairs every 24h without "
         L"reinstalling (user app_options always take priority). Keep off if "
         L"GitHub is unreachable.";
}

}  // namespace

WebDavSettingsDialog::WebDavSettingsDialog(Configurator& configurator)
    : configurator_(configurator) {}

WebDavSettingsDialog::~WebDavSettingsDialog() {
  if (sync_thread_.joinable()) {
    sync_thread_.join();
  }
}

LRESULT WebDavSettingsDialog::OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
  enabled_check_.Attach(GetDlgItem(IDC_WEBDAV_ENABLED));
  url_edit_.Attach(GetDlgItem(IDC_WEBDAV_URL));
  user_edit_.Attach(GetDlgItem(IDC_WEBDAV_USER));
  password_edit_.Attach(GetDlgItem(IDC_WEBDAV_PASSWORD));
  interval_combo_.Attach(GetDlgItem(IDC_WEBDAV_INTERVAL));
  last_sync_label_.Attach(GetDlgItem(IDC_WEBDAV_LAST_SYNC));
  status_edit_.Attach(GetDlgItem(IDC_WEBDAV_STATUS));
  sync_now_btn_.Attach(GetDlgItem(IDC_WEBDAV_SYNC_NOW));

  rules_enabled_check_.Attach(GetDlgItem(IDC_RULES_SYNC_ENABLED));
  rules_warn_label_.Attach(GetDlgItem(IDC_RULES_GITHUB_WARN));
  rules_status_label_.Attach(GetDlgItem(IDC_RULES_STATUS));
  rules_sync_now_btn_.Attach(GetDlgItem(IDC_RULES_SYNC_NOW));

  ok_btn_.Attach(GetDlgItem(IDOK));
  cancel_btn_.Attach(GetDlgItem(IDCANCEL));

  const WebDavSettings cfg = LoadWebDavSettings();
  enabled_check_.SetCheck(cfg.enabled ? BST_CHECKED : BST_UNCHECKED);
  url_edit_.SetWindowTextW(cfg.url.c_str());
  user_edit_.SetWindowTextW(cfg.username.c_str());
  password_edit_.SetWindowTextW(cfg.password.c_str());

  const LANGID lang = get_language_id();
  const DWORD presets[] = {1, 3, 6, 12, 24};
  int selected = -1;
  for (DWORD h : presets) {
    const std::wstring label = FormatIntervalLabel(h, lang);
    const int idx = interval_combo_.AddString(label.c_str());
    interval_combo_.SetItemData(idx, h);
    if (h == cfg.interval_hours)
      selected = idx;
  }
  if (selected < 0) {
    const std::wstring label = FormatIntervalLabel(cfg.interval_hours, lang);
    const int idx = interval_combo_.AddString(label.c_str());
    interval_combo_.SetItemData(idx, cfg.interval_hours);
    selected = idx;
  }
  interval_combo_.SetCurSel(selected);

  last_sync_label_.SetWindowTextW(
      FormatUnixTimestampLocal(cfg.last_sync_time).c_str());
  status_edit_.SetWindowTextW(
      cfg.last_status.empty() ? L"-" : cfg.last_status.c_str());

  const AutoPairRulesSettings rules = LoadAutoPairRulesSettings();
  rules_enabled_check_.SetCheck(rules.enabled ? BST_CHECKED : BST_UNCHECKED);
  UpdateRulesStatusText(rules);

  if (tooltip_.Create(m_hWnd, nullptr, nullptr,
                      WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP)) {
    tooltip_.SetMaxTipWidth(340);
    tooltip_.SetDelayTime(TTDT_AUTOPOP, 15000);
    std::wstring tip(RulesTooltipText(lang));
    tooltip_.AddTool(rules_enabled_check_, tip.c_str());
    tooltip_.AddTool(rules_warn_label_, tip.c_str());
    tooltip_.AddTool(rules_sync_now_btn_, tip.c_str());
    tooltip_.Activate(TRUE);
  }

  InitCtrlRects();
  CenterWindow();
  PresentDeployerDialog(m_hWnd);
  return TRUE;
}

LRESULT WebDavSettingsDialog::OnCtlColorStatic(UINT,
                                               WPARAM wParam,
                                               LPARAM lParam,
                                               BOOL& bHandled) {
  if (reinterpret_cast<HWND>(lParam) == rules_warn_label_.m_hWnd) {
    HDC hdc = reinterpret_cast<HDC>(wParam);
    ::SetTextColor(hdc, RGB(184, 52, 0));
    ::SetBkMode(hdc, TRANSPARENT);
    bHandled = TRUE;
    return reinterpret_cast<LRESULT>(::GetSysColorBrush(COLOR_BTNFACE));
  }
  bHandled = FALSE;
  return 0;
}

void WebDavSettingsDialog::UpdateRulesStatusText(
    const AutoPairRulesSettings& rules) {
  std::wostringstream oss;
  if (rules.rules_version > 0) {
    oss << L"v" << rules.rules_version;
  } else {
    oss << L"Built-in";
  }
  if (!rules.last_status.empty()) {
    oss << L" | " << rules.last_status;
  }
  rules_status_label_.SetWindowTextW(oss.str().c_str());
}

WebDavSettings WebDavSettingsDialog::ReadSettingsFromControls() const {
  WebDavSettings s;
  s.enabled = (enabled_check_.GetCheck() == BST_CHECKED);
  s.url = GetControlText(url_edit_);
  s.username = GetControlText(user_edit_);
  s.password = GetControlText(password_edit_);
  const int sel = interval_combo_.GetCurSel();
  DWORD hours = 6;
  if (sel != CB_ERR) {
    const DWORD_PTR data = interval_combo_.GetItemData(sel);
    if (data > 0)
      hours = static_cast<DWORD>(data);
  }
  s.interval_hours = hours;
  return s;
}

void WebDavSettingsDialog::SetBusy(bool busy) {
  syncing_ = busy;
  const BOOL enable = busy ? FALSE : TRUE;
  sync_now_btn_.EnableWindow(enable);
  rules_sync_now_btn_.EnableWindow(enable);
  ok_btn_.EnableWindow(enable);
  cancel_btn_.EnableWindow(enable);
  enabled_check_.EnableWindow(enable);
  url_edit_.EnableWindow(enable);
  user_edit_.EnableWindow(enable);
  password_edit_.EnableWindow(enable);
  interval_combo_.EnableWindow(enable);
  rules_enabled_check_.EnableWindow(enable);
}

LRESULT WebDavSettingsDialog::OnSyncNow(WORD, WORD, HWND, BOOL&) {
  if (syncing_)
    return 0;
  const WebDavSettings s = ReadSettingsFromControls();
  if (s.url.empty()) {
    MessageBoxW(L"WebDAV URL is required.", L"WebDAV", MB_ICONWARNING | MB_OK);
    return 0;
  }
  SaveWebDavSettings(s);
  SaveAutoPairRulesSyncEnabled(rules_enabled_check_.GetCheck() == BST_CHECKED);

  if (sync_thread_.joinable()) {
    sync_thread_.join();
  }
  SetBusy(true);
  status_edit_.SetWindowTextW(L"Syncing...");

  HWND hwnd = m_hWnd;
  sync_thread_ = std::thread([this, hwnd]() {
    auto* res = new WebDavSyncResult(RunWebDavSync(configurator_));
    if (::IsWindow(hwnd)) {
      ::PostMessageW(hwnd, WM_WEBDAV_SYNC_DONE, 0,
                     reinterpret_cast<LPARAM>(res));
    } else {
      delete res;
    }
  });
  return 0;
}

LRESULT WebDavSettingsDialog::OnSyncDone(UINT, WPARAM, LPARAM lParam, BOOL&) {
  if (sync_thread_.joinable()) {
    sync_thread_.join();
  }
  std::unique_ptr<WebDavSyncResult> res(
      reinterpret_cast<WebDavSyncResult*>(lParam));
  SetBusy(false);

  const WebDavSettings latest = LoadWebDavSettings();
  last_sync_label_.SetWindowTextW(
      FormatUnixTimestampLocal(latest.last_sync_time).c_str());
  if (res) {
    status_edit_.SetWindowTextW(res->message.c_str());
  }
  return 0;
}

LRESULT WebDavSettingsDialog::OnRulesSyncNow(WORD, WORD, HWND, BOOL&) {
  if (syncing_)
    return 0;
  SaveAutoPairRulesSyncEnabled(rules_enabled_check_.GetCheck() == BST_CHECKED);

  if (sync_thread_.joinable()) {
    sync_thread_.join();
  }
  SetBusy(true);
  rules_status_label_.SetWindowTextW(L"Fetching from GitHub...");

  HWND hwnd = m_hWnd;
  sync_thread_ = std::thread([hwnd]() {
    auto* res = new AutoPairRulesSyncResult(RunAutoPairRulesSync());
    if (::IsWindow(hwnd)) {
      ::PostMessageW(hwnd, WM_RULES_SYNC_DONE, 0,
                     reinterpret_cast<LPARAM>(res));
    } else {
      delete res;
    }
  });
  return 0;
}

LRESULT WebDavSettingsDialog::OnRulesSyncDone(UINT,
                                              WPARAM,
                                              LPARAM lParam,
                                              BOOL&) {
  if (sync_thread_.joinable()) {
    sync_thread_.join();
  }
  std::unique_ptr<AutoPairRulesSyncResult> res(
      reinterpret_cast<AutoPairRulesSyncResult*>(lParam));
  SetBusy(false);

  UpdateRulesStatusText(LoadAutoPairRulesSettings());
  return 0;
}

LRESULT WebDavSettingsDialog::OnOK(WORD, WORD, HWND, BOOL&) {
  if (syncing_)
    return 0;
  SaveWebDavSettings(ReadSettingsFromControls());
  SaveAutoPairRulesSyncEnabled(rules_enabled_check_.GetCheck() == BST_CHECKED);
  EndDialog(IDOK);
  return 0;
}

LRESULT WebDavSettingsDialog::OnCancel(WORD, WORD, HWND, BOOL&) {
  if (syncing_)
    return 0;
  EndDialog(IDCANCEL);
  return 0;
}

LRESULT WebDavSettingsDialog::OnClose(UINT, WPARAM, LPARAM, BOOL&) {
  if (syncing_)
    return 0;
  EndDialog(IDCANCEL);
  return 0;
}
