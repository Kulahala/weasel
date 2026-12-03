#pragma once

#include "resource.h"
#include <string>
#include <atlstr.h>
#include <Windows.h>
#include "resource.h"

#define MSG_BY_IDS(idInfo, idCap, uType)           \
  {                                                \
    CString info, cap;                             \
    info.LoadStringW(idInfo);                      \
    cap.LoadStringW(idCap);                        \
    LANGID langID = GetThreadUILanguage();         \
    MessageBoxExW(NULL, info, cap, uType, langID); \
  }

#define MSG_ID_CAP(info, idCap, uType)             \
  {                                                \
    CString cap;                                   \
    cap.LoadStringW(idCap);                        \
    LANGID langID = GetThreadUILanguage();         \
    MessageBoxExW(NULL, info, cap, uType, langID); \
  }

inline void PresentDeployerDialog(HWND hWnd) {
  if (!hWnd || !::IsWindow(hWnd))
    return;
  LONG_PTR exStyle = ::GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
  if ((exStyle & WS_EX_APPWINDOW) == 0) {
    ::SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle | WS_EX_APPWINDOW);
  }
  ::ShowWindow(hWnd, ::IsIconic(hWnd) ? SW_RESTORE : SW_SHOWNORMAL);
  ::SetWindowPos(hWnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  ::SetForegroundWindow(hWnd);
  ::BringWindowToTop(hWnd);
}
