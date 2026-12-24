#include "stdafx.h"
#include <resource.h>
#include <thread>
#include <shellapi.h>
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")
#include "WeaselTSF.h"
#include "LanguageBar.h"
#include "UpdateBadgeIcon.h"
#include "CandidateList.h"
#include <WeaselUtility.h>
#include <WeaselLanguageBarUpdateStatus.h>
#include <WeaselManualUpdatePolicy.h>

static void DecorateLangBarUpdateMenu(HMENU menu, LANGID language) {
  using namespace weasel::update_status;
  if (!menu)
    return;
  const auto state = Read();
  const wchar_t* status = Label(state, language);
  const auto chinese = PRIMARYLANGID(language) == LANG_CHINESE;
  const auto traditional = language == TEXTSERVICE_LANGID_HANT;
  std::wstring text = traditional ? L"\u6aa2\u67e5\u7a0b\u5f0f\u66f4\u65b0"
                      : chinese   ? L"\u68c0\u67e5\u7a0b\u5e8f\u66f4\u65b0"
                                  : L"Check for program updates";
  if (status)
    text += std::wstring(L" (") + status + L")";
  ModifyMenuW(menu, ID_WEASELTRAY_CHECKUPDATE, MF_BYCOMMAND | MF_STRING,
              ID_WEASELTRAY_CHECKUPDATE, text.c_str());
  const auto dictionary_state = Read(kDictionaryValue);
  std::wstring dictionary_text =
      traditional ? L"\u6aa2\u67e5\u9727\u51c7\u8a5e\u5eab"
      : chinese   ? L"\u68c0\u67e5\u96fe\u51c7\u8bcd\u5e93"
                  : L"Check Rime Ice dictionary";
  if (const auto* result = Label(dictionary_state, language))
    dictionary_text += std::wstring(L" (") + result + L")";
  InsertMenuW(menu, ID_WEASELTRAY_CHECKUPDATE, MF_BYCOMMAND | MF_STRING,
              kCheckDictionaryMenuId, dictionary_text.c_str());
  if (state == State::kAvailable) {
    InsertMenuW(menu, ID_WEASELTRAY_CHECKUPDATE, MF_BYCOMMAND | MF_STRING,
                weasel::manual_update::kDownloadUpdateMenuId,
                traditional ? L"\u4e0b\u8f09\u6b63\u5f0f\u7248\u66f4\u65b0"
                : chinese   ? L"\u4e0b\u8f7d\u6b63\u5f0f\u7248\u66f4\u65b0"
                            : L"Download stable update");
    InsertMenuW(menu, ID_WEASELTRAY_CHECKUPDATE, MF_BYCOMMAND | MF_STRING,
                kViewUpdateMenuId,
                traditional ? L"\u67e5\u770b\u66f4\u65b0"
                : chinese   ? L"\u67e5\u770b\u66f4\u65b0"
                            : L"View update");
  }
}

static const DWORD LANGBARITEMSINK_COOKIE = 0x42424242;

static void HMENU2ITfMenu(HMENU hMenu, ITfMenu* pTfMenu) {
  /* NOTE: Only limited functions are supported */
  int N = GetMenuItemCount(hMenu);
  for (int i = 0; i < N; i++) {
    MENUITEMINFO mii;
    mii.cbSize = sizeof(MENUITEMINFO);
    mii.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STRING | MIIM_STATE;
    mii.dwTypeData = NULL;
    if (GetMenuItemInfo(hMenu, i, TRUE, &mii)) {
      UINT id = mii.wID;
      if (mii.fType == MFT_SEPARATOR)
        pTfMenu->AddMenuItem(id, TF_LBMENUF_SEPARATOR, NULL, NULL, NULL, 0,
                             NULL);
      else if (mii.fType == MFT_STRING) {
        DWORD flags = (mii.fState & MFS_CHECKED) ? TF_LBMENUF_CHECKED : 0;
        if (mii.fState & MFS_GRAYED)
          flags |= TF_LBMENUF_GRAYED;
        mii.dwTypeData = (LPWSTR)malloc(sizeof(WCHAR) * (mii.cch + 1));
        mii.cch++;
        if (GetMenuItemInfo(hMenu, i, TRUE, &mii))
          pTfMenu->AddMenuItem(id, flags, NULL, NULL, mii.dwTypeData, mii.cch,
                               NULL);
        free(mii.dwTypeData);
      }
    }
  }
}

static LPCWSTR GetWeaselRegName() {
  LPCWSTR WEASEL_REG_NAME_;
  if (is_wow64())
    WEASEL_REG_NAME_ = L"Software\\WOW6432Node\\Rime\\Weasel";
  else
    WEASEL_REG_NAME_ = L"Software\\Rime\\Weasel";

  return WEASEL_REG_NAME_;
}

static bool open(const std::wstring& path) {
  return (uintptr_t)ShellExecuteW(NULL, L"open", path.c_str(), NULL, NULL,
                                  SW_SHOWNORMAL) > 32;
}

CLangBarItemButton::CLangBarItemButton(com_ptr<WeaselTSF> pTextService,
                                       REFGUID guid,
                                       weasel::UIStyle& style)
    : _status(0),
      _style(style),
      _current_schema_zhung_icon(),
      _current_schema_ascii_icon() {
  DllAddRef();

  _pLangBarItemSink = NULL;
  _cRef = 1;
  _pTextService = pTextService;
  _guid = guid;
  ascii_mode = false;
  _lastBadge = weasel::update_status::ReadBadge();
}

CLangBarItemButton::~CLangBarItemButton() {
  StopBadgeTimer();
  if (_cachedBadgeIcon)
    DestroyIcon(_cachedBadgeIcon);
  DllRelease();
}

STDMETHODIMP CLangBarItemButton::QueryInterface(REFIID riid, void** ppvObject) {
  if (ppvObject == NULL)
    return E_INVALIDARG;

  *ppvObject = NULL;
  if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfLangBarItem) ||
      IsEqualIID(riid, IID_ITfLangBarItemButton))
    *ppvObject = (ITfLangBarItemButton*)this;
  else if (IsEqualIID(riid, IID_ITfSource))
    *ppvObject = (ITfSource*)this;

  if (*ppvObject) {
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CLangBarItemButton::AddRef() {
  return ++_cRef;
}

STDMETHODIMP_(ULONG) CLangBarItemButton::Release() {
  LONG cr = --_cRef;
  assert(_cRef >= 0);
  if (_cRef == 0)
    delete this;
  return cr;
}

STDMETHODIMP CLangBarItemButton::GetInfo(TF_LANGBARITEMINFO* pInfo) {
  pInfo->clsidService = c_clsidTextService;
  pInfo->guidItem = _guid;
  pInfo->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_BTN_MENU |
                   TF_LBI_STYLE_SHOWNINTRAY;
  pInfo->ulSort = 1;
  lstrcpyW(pInfo->szDescription, L"WeaselTSF Button");
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::GetStatus(DWORD* pdwStatus) {
  *pdwStatus = _status;
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::Show(BOOL fShow) {
  SetLangbarStatus(TF_LBI_STATUS_HIDDEN, fShow ? FALSE : TRUE);
  return S_OK;
}

static LANGID GetActiveProfileLangId() {
  CComPtr<ITfInputProcessorProfileMgr> pInputProcessorProfileMgr;
  HRESULT hr = pInputProcessorProfileMgr.CoCreateInstance(
      CLSID_TF_InputProcessorProfiles, NULL, CLSCTX_ALL);
  if (FAILED(hr))
    return MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);

  TF_INPUTPROCESSORPROFILE profile;
  hr = pInputProcessorProfileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,
                                                   &profile);
  if (FAILED(hr))
    return MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);
  return profile.langid;
}

STDMETHODIMP CLangBarItemButton::GetTooltipString(BSTR* pbstrToolTip) {
  LANGID langid = get_language_id();
  if (langid == TEXTSERVICE_LANGID_HANS) {
    *pbstrToolTip = SysAllocString(L"左键切换模式，右键打开菜单");
  } else if (langid == TEXTSERVICE_LANGID_HANT) {
    *pbstrToolTip = SysAllocString(L"左鍵切換模式，右鍵打開菜單");
  } else {
    *pbstrToolTip = SysAllocString(
        L"Left-click to switch modes\n\nRight-click for more options");
  }

  return (*pbstrToolTip == NULL) ? E_OUTOFMEMORY : S_OK;
}

STDMETHODIMP CLangBarItemButton::OnClick(TfLBIClick click,
                                         POINT pt,
                                         const RECT* prcArea) {
  if (click == TF_LBI_CLK_LEFT) {
    _pTextService->_HandleLangBarMenuSelect(
        ascii_mode ? ID_WEASELTRAY_DISABLE_ASCII : ID_WEASELTRAY_ENABLE_ASCII);
    ascii_mode = !ascii_mode;
    if (_pLangBarItemSink) {
      _pLangBarItemSink->OnUpdate(TF_LBI_STATUS | TF_LBI_ICON);
    }
  } else if (click == TF_LBI_CLK_RIGHT) {
    /* Open menu */
    HWND hwnd = _pTextService->_GetFocusedContextWindow();
    if (hwnd != NULL) {
      LANGID langid = get_language_id();
      HMENU menu;
      if (langid == TEXTSERVICE_LANGID_HANS) {
        menu = LoadMenuW(g_hInst, MAKEINTRESOURCE(IDR_MENU_POPUP_HANS));
      } else if (langid == TEXTSERVICE_LANGID_HANT) {
        menu = LoadMenuW(g_hInst, MAKEINTRESOURCE(IDR_MENU_POPUP_HANT));
      } else {
        menu = LoadMenuW(g_hInst, MAKEINTRESOURCE(IDR_MENU_POPUP));
      }
      HMENU popupMenu = GetSubMenu(menu, 0);
      DecorateLangBarUpdateMenu(popupMenu, langid);
      UINT wID = TrackPopupMenuEx(
          popupMenu, TPM_NONOTIFY | TPM_RETURNCMD | TPM_HORPOSANIMATION, pt.x,
          pt.y, hwnd, NULL);
      DestroyMenu(menu);
      _pTextService->_HandleLangBarMenuSelect(wID);
    }
  }
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::InitMenu(ITfMenu* pMenu) {
  const auto langid = get_language_id();
  const int resource = langid == TEXTSERVICE_LANGID_HANS   ? IDR_MENU_POPUP_HANS
                       : langid == TEXTSERVICE_LANGID_HANT ? IDR_MENU_POPUP_HANT
                                                           : IDR_MENU_POPUP;
  HMENU menu = LoadMenuW(g_hInst, MAKEINTRESOURCE(resource));
  HMENU popupMenu = GetSubMenu(menu, 0);
  DecorateLangBarUpdateMenu(popupMenu, langid);
  if (popupMenu)
    HMENU2ITfMenu(popupMenu, pMenu);
  DestroyMenu(menu);
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::OnMenuSelect(UINT wID) {
  _pTextService->_HandleLangBarMenuSelect(wID);
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::GetIcon(HICON* phIcon) {
  const auto& path =
      ascii_mode ? _style.current_ascii_icon : _style.current_zhung_icon;
  const int width = GetSystemMetrics(SM_CXSMICON);
  const int height = GetSystemMetrics(SM_CYSMICON);
  const bool want_badge = _lastBadge != weasel::update_status::Badge::kNone;
  if (want_badge && _cachedBadgeIcon && _cachedBadge == _lastBadge &&
      _cachedBadgeAscii == ascii_mode && _cachedBadgePath == path &&
      _cachedBadgeWidth == width && _cachedBadgeHeight == height) {
    *phIcon = CopyIcon(_cachedBadgeIcon);
    if (*phIcon)
      return S_OK;
  }
  const bool custom = !path.empty();
  *phIcon = static_cast<HICON>(LoadImageW(
      custom ? nullptr : g_hInst,
      custom ? path.c_str() : MAKEINTRESOURCEW(ascii_mode ? IDI_EN : IDI_ZH),
      IMAGE_ICON, width, height, custom ? LR_LOADFROMFILE : LR_SHARED));
  if (!*phIcon)
    return E_FAIL;
  if (!want_badge)
    return S_OK;
  if (const auto icon =
          weasel::update_status::AddBadge(*phIcon, _lastBadge, width, height)) {
    if (_cachedBadgeIcon)
      DestroyIcon(_cachedBadgeIcon);
    _cachedBadgeIcon = icon;
    _cachedBadge = _lastBadge;
    _cachedBadgeAscii = ascii_mode;
    _cachedBadgePath = path;
    _cachedBadgeWidth = width;
    _cachedBadgeHeight = height;
    if (const auto copy = CopyIcon(icon)) {
      if (custom)
        DestroyIcon(*phIcon);
      *phIcon = copy;
    }
  }
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::GetText(BSTR* pbstrText) {
  *pbstrText = SysAllocString(L"WeaselTSF Button");
  return (*pbstrText == NULL) ? E_OUTOFMEMORY : S_OK;
}

STDMETHODIMP CLangBarItemButton::AdviseSink(REFIID riid,
                                            IUnknown* punk,
                                            DWORD* pdwCookie) {
  if (!IsEqualIID(riid, IID_ITfLangBarItemSink))
    return CONNECT_E_CANNOTCONNECT;
  if (_pLangBarItemSink != NULL)
    return CONNECT_E_ADVISELIMIT;

  if (punk->QueryInterface(IID_ITfLangBarItemSink,
                           (LPVOID*)&_pLangBarItemSink) != S_OK) {
    _pLangBarItemSink = NULL;
    return E_NOINTERFACE;
  }
  _lastBadge = weasel::update_status::ReadBadge();
  _badgeWindow = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0,
                                 HWND_MESSAGE, nullptr, g_hInst, nullptr);
  if (_badgeWindow && (!SetWindowSubclass(_badgeWindow, BadgeWindowProc, 1,
                                          reinterpret_cast<DWORD_PTR>(this)) ||
                       !SetTimer(_badgeWindow, 1, 3000, nullptr)))
    StopBadgeTimer();
  *pdwCookie = LANGBARITEMSINK_COOKIE;
  return S_OK;
}

STDMETHODIMP CLangBarItemButton::UnadviseSink(DWORD dwCookie) {
  if (dwCookie != LANGBARITEMSINK_COOKIE || _pLangBarItemSink == NULL)
    return CONNECT_E_NOCONNECTION;
  StopBadgeTimer();
  _pLangBarItemSink = NULL;
  return S_OK;
}

void CLangBarItemButton::StopBadgeTimer() {
  if (_badgeWindow) {
    KillTimer(_badgeWindow, 1);
    RemoveWindowSubclass(_badgeWindow, BadgeWindowProc, 1);
    DestroyWindow(_badgeWindow);
    _badgeWindow = nullptr;
  }
}

LRESULT CALLBACK CLangBarItemButton::BadgeWindowProc(HWND hwnd,
                                                     UINT message,
                                                     WPARAM wparam,
                                                     LPARAM lparam,
                                                     UINT_PTR,
                                                     DWORD_PTR data) {
  if (message != WM_TIMER || wparam != 1)
    return DefSubclassProc(hwnd, message, wparam, lparam);
  auto* item = reinterpret_cast<CLangBarItemButton*>(data);
  if (!(item->_status & (TF_LBI_STATUS_HIDDEN | TF_LBI_STATUS_DISABLED))) {
    const auto badge = weasel::update_status::ReadBadge();
    if (badge != item->_lastBadge) {
      item->_lastBadge = badge;
      auto sink = item->_pLangBarItemSink;
      if (sink)
        sink->OnUpdate(TF_LBI_ICON);
    }
  }
  return 0;
}

void CLangBarItemButton::UpdateWeaselStatus(weasel::Status stat) {
  if (stat.ascii_mode != ascii_mode) {
    ascii_mode = stat.ascii_mode;
  }
  if (_current_schema_zhung_icon != _style.current_zhung_icon) {
    _current_schema_zhung_icon = _style.current_zhung_icon;
  }
  if (_current_schema_ascii_icon != _style.current_ascii_icon) {
    _current_schema_ascii_icon = _style.current_ascii_icon;
  }
  if (_pLangBarItemSink) {
    _pLangBarItemSink->OnUpdate(TF_LBI_STATUS | TF_LBI_ICON);
  }
}

void CLangBarItemButton::SetLangbarStatus(DWORD dwStatus, BOOL fSet) {
  BOOL isChange = FALSE;

  if (fSet) {
    if (!(_status & dwStatus)) {
      _status |= dwStatus;
      isChange = TRUE;
    }
  } else {
    if (_status & dwStatus) {
      _status &= ~dwStatus;
      isChange = TRUE;
    }
  }

  if (isChange && _pLangBarItemSink) {
    _pLangBarItemSink->OnUpdate(TF_LBI_STATUS | TF_LBI_ICON);
  }

  return;
}

std::wstring WeaselTSF::_GetRootDir() {
  std::wstring dir{};
  RegGetStringValue(HKEY_LOCAL_MACHINE, GetWeaselRegName(), L"WeaselRoot", dir);
  return dir;
}

void WeaselTSF::_HandleLangBarMenuSelect(UINT wID) {
  std::wstring dir{};
  switch (wID) {
    case 0:
      break;
    case weasel::update_status::kViewUpdateMenuId:
      open(weasel::update_status::kReleasePage);
      break;
    case weasel::update_status::kCheckDictionaryMenuId: {
      ::AllowSetForegroundWindow(ASFW_ANY);
      if (!m_client.TrayCommand(wID)) {
        const bool zh = PRIMARYLANGID(get_language_id()) == LANG_CHINESE;
        MessageBoxW(
            _GetFocusedContextWindow(),
            zh ? L"\u65e0\u6cd5\u542f\u52a8\u8bcd\u5e93\u66f4\u65b0\u3002"
                 L"\u5982\u679c\u6b63\u5728\u8fd0\u884c\u6e38\u620f\uff0c"
                 L"\u8bf7\u9000\u51fa\u6e38\u620f\u540e\u91cd\u8bd5\u3002"
               : L"Could not start dictionary update. Close a running "
                 L"game, if any, and try again.",
            L"Rime Ice", MB_OK | MB_ICONWARNING);
      }
      break;
    }
    case weasel::manual_update::kDownloadUpdateMenuId:
    case ID_WEASELTRAY_CHECKUPDATE: {
      ::AllowSetForegroundWindow(ASFW_ANY);
      if (!m_client.TrayCommand(wID)) {
        const bool chinese = PRIMARYLANGID(get_language_id()) == LANG_CHINESE;
        MessageBoxW(_GetFocusedContextWindow(),
                    chinese
                        ? L"\u65e0\u6cd5\u5c06\u68c0\u67e5\u8bf7\u6c42"
                          L"\u53d1\u7ed9\u5c0f\u72fc\u6beb\u670d\u52a1\u3002"
                          L"\u8bf7\u91cd\u542f\u7b97\u6cd5\u670d\u52a1\u540e"
                          L"\u91cd\u8bd5\u3002"
                        : L"Could not request an update check. Restart the "
                          L"Weasel service and try again.",
                    chinese ? L"\u68c0\u67e5\u7a0b\u5e8f\u66f4\u65b0"
                            : L"Check for program updates",
                    MB_OK | MB_ICONWARNING);
      }
      break;
    }
    case ID_WEASELTRAY_RERUN_SERVICE:
    case ID_WEASELTRAY_INSTALLDIR:
      if (RegGetStringValue(HKEY_LOCAL_MACHINE, GetWeaselRegName(),
                            L"WeaselRoot", dir) == ERROR_SUCCESS) {
        if (wID == ID_WEASELTRAY_RERUN_SERVICE) {
          std::thread th([dir]() {
            ShellExecuteW(NULL, L"open", (dir + L"\\start_service.bat").c_str(),
                          NULL, dir.c_str(), SW_HIDE);
          });
          th.detach();
        } else
          open(dir);
      }
      break;
    case ID_WEASELTRAY_USERCONFIG:
      if (FAILED(RegGetStringValue(HKEY_CURRENT_USER, L"Software\\Rime\\Weasel",
                                   L"RimeUserDir", dir)) ||
          dir.empty()) {
        WCHAR _path[MAX_PATH] = {0};
        ExpandEnvironmentStringsW(L"%AppData%\\Rime", _path, _countof(_path));
        dir = std::wstring(_path);
      }
      if (!dir.empty() && fs::exists(dir))
        open(dir);
      else
        MessageBoxW(NULL, (L"Not found: " + dir).c_str(), L"RimeUserDir",
                    MB_ICONERROR | MB_OK);
      break;
    case ID_WEASELTRAY_LOGDIR:
      open(WeaselLogPath().wstring());
      break;
    case ID_WEASELTRAY_WIKI:
      open(L"https://rime.im/docs/");
      break;
    case ID_WEASELTRAY_FORUM:
      open(L"https://rime.im/discuss/");
      break;
    default:
      ::AllowSetForegroundWindow(ASFW_ANY);
      m_client.TrayCommand(wID);
      break;
  }
}

HWND WeaselTSF::_GetFocusedContextWindow() {
  HWND hwnd = NULL;
  ITfDocumentMgr* pDocMgr;
  if (_pThreadMgr->GetFocus(&pDocMgr) == S_OK && pDocMgr != NULL) {
    ITfContext* pContext;
    if (pDocMgr->GetTop(&pContext) == S_OK && pContext != NULL) {
      ITfContextView* pContextView;
      if (pContext->GetActiveView(&pContextView) == S_OK &&
          pContextView != NULL) {
        pContextView->GetWnd(&hwnd);
        pContextView->Release();
      }
      pContext->Release();
    }
    pDocMgr->Release();
  }

  if (hwnd == NULL) {
    HWND hwndForeground = GetForegroundWindow();
    if (GetWindowThreadProcessId(hwndForeground, NULL) == GetCurrentThreadId())
      hwnd = hwndForeground;
  }

  return hwnd;
}

BOOL WeaselTSF::_InitLanguageBar() {
  com_ptr<ITfLangBarItemMgr> pLangBarItemMgr;
  BOOL fRet = FALSE;

  if (_pThreadMgr->QueryInterface(&pLangBarItemMgr) != S_OK)
    return FALSE;

  if ((_pLangBarButton = new CLangBarItemButton(this, GUID_LBI_INPUTMODE,
                                                _cand->style())) == NULL)
    return FALSE;

  if (pLangBarItemMgr->AddItem(_pLangBarButton) != S_OK) {
    _pLangBarButton = NULL;
    return FALSE;
  }

  _pLangBarButton->Show(TRUE);
  fRet = TRUE;

  return fRet;
}

void WeaselTSF::_UninitLanguageBar() {
  com_ptr<ITfLangBarItemMgr> pLangBarItemMgr;

  if (_pLangBarButton == NULL)
    return;

  if (_pThreadMgr->QueryInterface(&pLangBarItemMgr) == S_OK) {
    pLangBarItemMgr->RemoveItem(_pLangBarButton);
  }

  _pLangBarButton = NULL;
}

void WeaselTSF::_UpdateLanguageBar(weasel::Status stat) {
  if (!_pLangBarButton)
    return;
  DWORD flags;
  _GetCompartmentDWORD(flags, GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION);
  if (stat.ascii_mode)
    flags &= (~TF_CONVERSIONMODE_NATIVE);
  else
    flags |= TF_CONVERSIONMODE_NATIVE;
  if (stat.full_shape)
    flags |= TF_CONVERSIONMODE_FULLSHAPE;
  else
    flags &= (~TF_CONVERSIONMODE_FULLSHAPE);
  _SetCompartmentDWORD(flags, GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION);

  _pLangBarButton->UpdateWeaselStatus(stat);
}

void WeaselTSF::_ShowLanguageBar(BOOL show) {
  if (!_pLangBarButton)
    return;
  _pLangBarButton->Show(show);
}

void WeaselTSF::_EnableLanguageBar(BOOL enable) {
  if (!_pLangBarButton)
    return;
  _pLangBarButton->SetLangbarStatus(TF_LBI_STATUS_DISABLED, !enable);
}
