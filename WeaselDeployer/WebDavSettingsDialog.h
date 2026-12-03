#pragma once

#include "resource.h"
#include "WebDavSync.h"
#include <CDialogDpiAware.h>
#include <thread>

class Configurator;

class WebDavSettingsDialog : public CDialogDpiAware<WebDavSettingsDialog> {
 public:
  enum { IDD = IDD_WEBDAV_SETTING };
  static constexpr UINT WM_WEBDAV_SYNC_DONE = WM_APP + 42;

  explicit WebDavSettingsDialog(Configurator& configurator);
  ~WebDavSettingsDialog();

 protected:
  BEGIN_MSG_MAP(WebDavSettingsDialog)
  CHAIN_MSG_MAP(CDialogDpiAware<WebDavSettingsDialog>)
  MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
  MESSAGE_HANDLER(WM_CLOSE, OnClose)
  MESSAGE_HANDLER(WM_WEBDAV_SYNC_DONE, OnSyncDone)
  COMMAND_HANDLER(IDC_WEBDAV_SYNC_NOW, BN_CLICKED, OnSyncNow)
  COMMAND_ID_HANDLER(IDOK, OnOK)
  COMMAND_ID_HANDLER(IDCANCEL, OnCancel)
  END_MSG_MAP()

  LRESULT OnInitDialog(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnClose(UINT, WPARAM, LPARAM, BOOL&);
  LRESULT OnSyncDone(UINT, WPARAM wParam, LPARAM lParam, BOOL&);
  LRESULT OnSyncNow(WORD, WORD, HWND, BOOL&);
  LRESULT OnOK(WORD, WORD, HWND, BOOL&);
  LRESULT OnCancel(WORD, WORD, HWND, BOOL&);

  WebDavSettings ReadSettingsFromControls() const;
  void SetBusy(bool busy);

  Configurator& configurator_;
  bool syncing_ = false;
  std::thread sync_thread_;

  CButton enabled_check_;
  CEdit url_edit_;
  CEdit user_edit_;
  CEdit password_edit_;
  CComboBox interval_combo_;
  CStatic last_sync_label_;
  CEdit status_edit_;
  CButton sync_now_btn_;
  CButton ok_btn_;
  CButton cancel_btn_;
};
