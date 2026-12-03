#include "stdafx.h"
#include "WeaselTSF.h"
#include "EditSession.h"
#include "ResponseParser.h"
#include "CandidateList.h"

namespace {
struct ScopedBoolFlag {
  bool& flag;
  bool prev;
  explicit ScopedBoolFlag(bool& f) : flag(f), prev(f) { flag = true; }
  ~ScopedBoolFlag() { flag = prev; }
};
}  // namespace

/* Start Composition */
class CStartCompositionEditSession : public CEditSession {
 public:
  CStartCompositionEditSession(com_ptr<WeaselTSF> pTextService,
                               com_ptr<ITfContext> pContext,
                               BOOL fCUASWorkaroundEnabled)
      : CEditSession(pTextService, pContext) {
    _fCUASWorkaroundEnabled = fCUASWorkaroundEnabled;
  }

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  BOOL _fCUASWorkaroundEnabled;
};

STDMETHODIMP CStartCompositionEditSession::DoEditSession(TfEditCookie ec) {
  ScopedBoolFlag suppress(_pTextService->_SuppressAutoPairResetRef());
  HRESULT hr = E_FAIL;
  com_ptr<ITfInsertAtSelection> pInsertAtSelection;
  com_ptr<ITfRange> pRangeComposition;
  if (_pContext->QueryInterface(IID_ITfInsertAtSelection,
                                (LPVOID*)&pInsertAtSelection) != S_OK)
    return hr;
  if (pInsertAtSelection->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, NULL, 0,
                                                &pRangeComposition) != S_OK)
    return hr;

  com_ptr<ITfContextComposition> pContextComposition;
  com_ptr<ITfComposition> pComposition;
  if (_pContext->QueryInterface(IID_ITfContextComposition,
                                (LPVOID*)&pContextComposition) != S_OK)
    return hr;
  if ((pContextComposition->StartComposition(
           ec, pRangeComposition, _pTextService, &pComposition) == S_OK) &&
      (pComposition != NULL)) {
    _pTextService->_SetComposition(pComposition);

    /* set selection */
    TF_SELECTION tfSelection;
    pRangeComposition->Collapse(ec, TF_ANCHOR_END);
    tfSelection.range = pRangeComposition;
    tfSelection.style.ase = TF_AE_NONE;
    tfSelection.style.fInterimChar = FALSE;
    _pContext->SetSelection(ec, 1, &tfSelection);

    // The old composition's range is still visible while its asynchronous
    // end session is pending. Position only after the new composition has
    // actually been created, not from the response handler's stale range.
    _pTextService->_UpdateCompositionWindow(_pContext);
  }

  return hr;
}

void WeaselTSF::_StartComposition(com_ptr<ITfContext> pContext,
                                  BOOL fCUASWorkaroundEnabled) {
  com_ptr<CStartCompositionEditSession> pStartCompositionEditSession;
  pStartCompositionEditSession.Attach(
      new CStartCompositionEditSession(this, pContext, fCUASWorkaroundEnabled));
  _cand->StartUI();
  if (pStartCompositionEditSession != nullptr) {
    HRESULT hr;
    pContext->RequestEditSession(_tfClientId, pStartCompositionEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
  }
}

/* End Composition */
class CEndCompositionEditSession : public CEditSession {
 public:
  CEndCompositionEditSession(com_ptr<WeaselTSF> pTextService,
                             com_ptr<ITfContext> pContext,
                             com_ptr<ITfComposition> pComposition,
                             BOOL clear = TRUE,
                             int caretBackOffset = 0,
                             wchar_t pairedOpen = 0,
                             wchar_t pairedClose = 0)
      : CEditSession(pTextService, pContext),
        _clear(clear),
        _caretBackOffset(caretBackOffset),
        _pairedOpen(pairedOpen),
        _pairedClose(pairedClose) {
    _pComposition = pComposition;
  }

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  com_ptr<ITfComposition> _pComposition;
  BOOL _clear;
  int _caretBackOffset;
  wchar_t _pairedOpen;
  wchar_t _pairedClose;
};

STDMETHODIMP CEndCompositionEditSession::DoEditSession(TfEditCookie ec) {
  /* Clear the dummy text we set before, if any. */
  if (_pComposition == nullptr)
    return S_OK;
  // Avoid null pointer dereference
  if (!_pTextService || !_pContext)
    return S_OK;

  ScopedBoolFlag suppress(_pTextService->_SuppressAutoPairResetRef());
  _pTextService->_ClearCompositionDisplayAttributes(ec, _pContext);

  com_ptr<ITfRange> pCompositionRange;
  if (_clear && _pComposition->GetRange(&pCompositionRange) == S_OK)
    pCompositionRange->SetText(ec, 0, L"", 0);

  // Drop ownership before EndComposition(). Some applications notify
  // OnCompositionTerminated synchronously while the old composition ends.
  // Keeping it as the current composition makes that normal notification
  // look like an external abort and can clear a new Rime composition during
  // auto-commit.
  if (_pTextService && _pTextService->_IsCurrentComposition(_pComposition))
    _pTextService->_FinalizeComposition();
  _pComposition->EndComposition(ec);

  if (_caretBackOffset > 0 && _pairedClose != 0) {
    TF_SELECTION tfSelection = {};
    ULONG cFetched = 0;
    if (_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &tfSelection,
                                &cFetched) == S_OK &&
        cFetched == 1 && tfSelection.range != NULL) {
      com_ptr<ITfRange> pCheckRange;
      if (tfSelection.range->Clone(&pCheckRange) == S_OK && pCheckRange) {
        LONG cch = 0;
        pCheckRange->Collapse(ec, TF_ANCHOR_END);
        if (pCheckRange->ShiftStart(ec, -_caretBackOffset, &cch, NULL) ==
                S_OK &&
            cch == -_caretBackOffset) {
          WCHAR buf[4] = {0};
          ULONG got = 0;
          if (pCheckRange->GetText(ec, 0, buf, 1, &got) == S_OK && got == 1 &&
              buf[0] == _pairedClose) {
            pCheckRange->Collapse(ec, TF_ANCHOR_START);
            TF_SELECTION newSel;
            newSel.range = pCheckRange;
            newSel.style.ase = TF_AE_NONE;
            newSel.style.fInterimChar = FALSE;
            if (_pContext->SetSelection(ec, 1, &newSel) == S_OK) {
              _pTextService->_SetAutoPairState(_pairedOpen, _pairedClose, true);
            }
          }
        }
      }
      tfSelection.range->Release();
    }
  }
  return S_OK;
}

void WeaselTSF::_EndComposition(com_ptr<ITfContext> pContext,
                                BOOL clear,
                                BOOL endUI,
                                int caretBackOffset,
                                wchar_t pairedOpen,
                                wchar_t pairedClose) {
  CEndCompositionEditSession* pEditSession;
  HRESULT hr;
  com_ptr<ITfComposition> pComposition = _pComposition;

  if (endUI)
    _cand->EndUI();
  if ((pEditSession = new CEndCompositionEditSession(
           this, pContext, pComposition, clear, caretBackOffset, pairedOpen,
           pairedClose)) != NULL) {
    pContext->RequestEditSession(_tfClientId, pEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
    pEditSession->Release();
  }
}

/* Get Text Extent */
class CGetTextExtentEditSession : public CEditSession {
 public:
  CGetTextExtentEditSession(com_ptr<WeaselTSF> pTextService,
                            com_ptr<ITfContext> pContext,
                            com_ptr<ITfContextView> pContextView,
                            com_ptr<ITfComposition> pComposition,
                            bool enhancedPosition)
      : CEditSession(pTextService, pContext) {
    _pContextView = pContextView;
    _pComposition = pComposition;
    _enhancedPosition = enhancedPosition;
  }

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  com_ptr<ITfContextView> _pContextView;
  com_ptr<ITfComposition> _pComposition;
  bool _enhancedPosition;
};

STDMETHODIMP CGetTextExtentEditSession::DoEditSession(TfEditCookie ec) {
  com_ptr<ITfInsertAtSelection> pInsertAtSelection;
  com_ptr<ITfRange> pRangeComposition;
  ITfRange* pRange;
  RECT rc;
  BOOL fClipped;
  TF_SELECTION selection;
  ULONG nSelection;

  if (FAILED(_pContext->QueryInterface(IID_ITfInsertAtSelection,
                                       (LPVOID*)&pInsertAtSelection)))
    return E_FAIL;
  if (FAILED(_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection,
                                     &nSelection)))
    return E_FAIL;

  if (_pComposition != nullptr && _pComposition->GetRange(&pRange) == S_OK) {
    pRange->Collapse(ec, TF_ANCHOR_START);
  } else {
    // composition end
    // note: selection.range is always an empty range
    pRange = selection.range;
  }

  if ((_pContextView->GetTextExt(ec, pRange, &rc, &fClipped)) == S_OK &&
      (rc.left != 0 || rc.top != 0)) {
    // get the foreground window pos and check if rc from GetTextExt is out of
    // window
    if (_enhancedPosition) {
      HWND hwnd;
      RECT rcForegroundWindow;
      hwnd = GetForegroundWindow();
      ::GetWindowRect(hwnd, &rcForegroundWindow);

      if (rc.left < rcForegroundWindow.left ||
          rc.left > rcForegroundWindow.right ||
          rc.top < rcForegroundWindow.top ||
          rc.top > rcForegroundWindow.bottom) {
        POINT pt;
        bool hasCaret = ::GetCaretPos(&pt);
        int offsetx = rcForegroundWindow.left - rc.left + (hasCaret ? pt.x : 0);
        int offsety = rcForegroundWindow.top - rc.top + (hasCaret ? pt.y : 0);
        rc.left += offsetx;
        rc.right += offsetx;
        rc.top += offsety;
        rc.bottom += offsety;
      }
    }
    _pTextService->_SetCompositionPosition(rc);
  }
  return S_OK;
}

/* Composition Window Handling */
BOOL WeaselTSF::_UpdateCompositionWindow(com_ptr<ITfContext> pContext) {
  com_ptr<ITfContextView> pContextView;
  if (pContext->GetActiveView(&pContextView) != S_OK)
    return FALSE;
  com_ptr<CGetTextExtentEditSession> pEditSession;
  pEditSession.Attach(
      new CGetTextExtentEditSession(this, pContext, pContextView, _pComposition,
                                    _cand->style().enhanced_position));
  if (pEditSession == NULL) {
    return FALSE;
  }
  HRESULT hr;
  pContext->RequestEditSession(_tfClientId, pEditSession,
                               TF_ES_ASYNCDONTCARE | TF_ES_READ, &hr);
  return SUCCEEDED(hr);
}

void WeaselTSF::_SetCompositionPosition(const RECT& rc) {
  /* Test if rect is valid.
   * If it is invalid during CUAS test, we need to apply CUAS workaround */
  if (!_fCUASWorkaroundTested) {
    _fCUASWorkaroundTested = TRUE;
    if (rc.top == rc.bottom) {
      _fCUASWorkaroundEnabled = TRUE;
      return;
    }
  }
  RECT _rc;
  _rc.left = _rc.right = rc.left;
  _rc.top = _rc.bottom = rc.bottom;
  m_client.UpdateInputPosition(rc);
  _cand->UpdateInputPosition(rc);
  _FlushPendingUI();
}

void WeaselTSF::_FlushPendingUI() {
  if (!_hasPendingUI || !_pendingUIContext)
    return;
  auto context = std::move(_pendingUIContext);
  auto status = _pendingUIStatus;
  _hasPendingUI = false;
  _UpdateUI(*context, status);
}

/* Inline Preedit */
class CInlinePreeditEditSession : public CEditSession {
 public:
  CInlinePreeditEditSession(com_ptr<WeaselTSF> pTextService,
                            com_ptr<ITfContext> pContext,
                            com_ptr<ITfComposition> pComposition,
                            const std::shared_ptr<weasel::Context> context)
      : CEditSession(pTextService, pContext),
        _pComposition(pComposition),
        _context(context) {}

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  com_ptr<ITfComposition> _pComposition;
  const std::shared_ptr<weasel::Context> _context;
};

STDMETHODIMP CInlinePreeditEditSession::DoEditSession(TfEditCookie ec) {
  ScopedBoolFlag suppress(_pTextService->_SuppressAutoPairResetRef());
  std::wstring preedit = _context->preedit.str;

  com_ptr<ITfRange> pRangeComposition;
  if (_pComposition == nullptr)
    return E_FAIL;
  if ((_pComposition->GetRange(&pRangeComposition)) != S_OK)
    return E_FAIL;

  if ((pRangeComposition->SetText(ec, 0, preedit.c_str(),
                                  static_cast<LONG>(preedit.length()))) != S_OK)
    return E_FAIL;

  /* TODO: Check the availability and correctness of these values */
  int sel_cursor = -1;
  for (size_t i = 0; i < _context->preedit.attributes.size(); i++) {
    if (_context->preedit.attributes.at(i).type == weasel::HIGHLIGHTED) {
      sel_cursor = _context->preedit.attributes.at(i).range.cursor;
      break;
    }
  }

  _pTextService->_SetCompositionDisplayAttributes(ec, _pContext,
                                                  pRangeComposition);

  /* Set caret */
  LONG cch;
  TF_SELECTION tfSelection;
  if (sel_cursor < 0) {
    pRangeComposition->Collapse(ec, TF_ANCHOR_END);
  } else {
    pRangeComposition->Collapse(ec, TF_ANCHOR_START);
    pRangeComposition->ShiftStart(ec, sel_cursor, &cch, NULL);
  }
  tfSelection.range = pRangeComposition;
  tfSelection.style.ase = TF_AE_NONE;
  tfSelection.style.fInterimChar = FALSE;
  _pContext->SetSelection(ec, 1, &tfSelection);

  return S_OK;
}

BOOL WeaselTSF::_ShowInlinePreedit(
    com_ptr<ITfContext> pContext,
    const std::shared_ptr<weasel::Context> context) {
  com_ptr<CInlinePreeditEditSession> pEditSession;
  pEditSession.Attach(
      new CInlinePreeditEditSession(this, pContext, _pComposition, context));
  if (pEditSession != NULL) {
    HRESULT hr;
    pContext->RequestEditSession(_tfClientId, pEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
  }
  return TRUE;
}

/* Update Composition */
class CInsertTextEditSession : public CEditSession {
 public:
  CInsertTextEditSession(com_ptr<WeaselTSF> pTextService,
                         com_ptr<ITfContext> pContext,
                         com_ptr<ITfComposition> pComposition,
                         const std::wstring& text)
      : CEditSession(pTextService, pContext),
        _text(text),
        _pComposition(pComposition) {}

  /* ITfEditSession */
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  std::wstring _text;
  com_ptr<ITfComposition> _pComposition;
};

STDMETHODIMP CInsertTextEditSession::DoEditSession(TfEditCookie ec) {
  ScopedBoolFlag suppress(_pTextService->_SuppressAutoPairResetRef());
  com_ptr<ITfRange> pRange;
  TF_SELECTION tfSelection;
  HRESULT hRet = S_OK;

  if (_pComposition == nullptr)
    return E_FAIL;
  if (FAILED(_pComposition->GetRange(&pRange)))
    return E_FAIL;

  if (FAILED(pRange->SetText(ec, 0, _text.c_str(),
                             static_cast<LONG>(_text.length()))))
    return E_FAIL;

  /* update the selection to an insertion point just past the inserted text. */
  pRange->Collapse(ec, TF_ANCHOR_END);

  tfSelection.range = pRange;
  tfSelection.style.ase = TF_AE_NONE;
  tfSelection.style.fInterimChar = FALSE;

  _pContext->SetSelection(ec, 1, &tfSelection);

  return hRet;
}

BOOL WeaselTSF::_InsertText(com_ptr<ITfContext> pContext,
                            const std::wstring& text) {
  CInsertTextEditSession* pEditSession;
  HRESULT hr;

  if ((pEditSession = new CInsertTextEditSession(this, pContext, _pComposition,
                                                 text)) != NULL) {
    pContext->RequestEditSession(_tfClientId, pEditSession,
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
    pEditSession->Release();
  }

  return TRUE;
}

void WeaselTSF::_UpdateComposition(com_ptr<ITfContext> pContext) {
  HRESULT hr;

  _pEditSessionContext = pContext;

  _pEditSessionContext->RequestEditSession(
      _tfClientId, this, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
  _async_edit = !!(hr == TF_S_ASYNC);
}

/* Composition State */
STDMETHODIMP WeaselTSF::OnCompositionTerminated(TfEditCookie ecWrite,
                                                ITfComposition* pComposition) {
  // NOTE:
  // This will be called when an edit session ended up with an empty composition
  // string, Even if it is closed normally. Silly M$.

  // EndComposition() may generate this callback for the composition we just
  // closed. Only an active, matching composition is an external termination.
  if (!_IsCurrentComposition(pComposition))
    return S_OK;

  // A host may terminate the empty TSF composition used for a non-inline
  // preedit. Keep Rime's composing state; the next key will create a fresh
  // TSF composition. Only an inactive Rime session should be aborted here.
  if (_status.composing) {
    _FinalizeComposition();
    return S_OK;
  }

  _AbortComposition();
  return S_OK;
}

void WeaselTSF::_AbortComposition(bool clear) {
  m_client.ClearComposition();
  if (_IsComposing()) {
    _EndComposition(_pEditSessionContext, clear);
  } else {
    // The host may terminate the TSF composition before focus-loss cleanup.
    // End the candidate UI even when the composition pointer is already gone.
    _cand->EndUI();
  }
  _committed = TRUE;
  _cand->Destroy();
}

void WeaselTSF::_FinalizeComposition() {
  _pComposition = nullptr;
}

void WeaselTSF::_SetComposition(com_ptr<ITfComposition> pComposition) {
  _pComposition = pComposition;
}

BOOL WeaselTSF::_IsComposing() {
  return _pComposition != NULL;
}

BOOL WeaselTSF::_IsCurrentComposition(ITfComposition* pComposition) {
  return _pComposition != nullptr && _pComposition == pComposition;
}

namespace {
struct AutoPairDef {
  wchar_t open;
  wchar_t close;
};
constexpr AutoPairDef kAutoPairs[] = {
    {L'（', L'）'}, {L'【', L'】'}, {L'《', L'》'}, {L'「', L'」'},
    {L'『', L'』'}, {L'(', L')'},   {L'[', L']'},   {L'{', L'}'},
};

wchar_t ExpectedClosingKeyAscii(wchar_t closeChar) {
  switch (closeChar) {
    case L'）':
    case L')':
      return L')';
    case L'】':
    case L']':
      return L']';
    case L'》':
    case L'〉':
    case L'>':
      return L'>';
    case L'」':
    case L'』':
    case L'}':
      return L'}';
    case L'”':
    case L'"':
      return L'"';
    case L'’':
    case L'\'':
      return L'\'';
    default:
      if (closeChar >= 0x21 && closeChar <= 0x7E) {
        return closeChar;
      }
      return 0;
  }
}

int HexNibble(wchar_t c) {
  if (c >= L'0' && c <= L'9')
    return c - L'0';
  if (c >= L'a' && c <= L'f')
    return c - L'a' + 10;
  if (c >= L'A' && c <= L'F')
    return c - L'A' + 10;
  return -1;
}

bool ParseHexCodePoint4(const std::wstring& s, size_t pos, wchar_t& out) {
  int val = 0;
  for (size_t i = 0; i < 4; ++i) {
    int n = HexNibble(s[pos + i]);
    if (n < 0)
      return false;
    val = (val << 4) | n;
  }
  out = static_cast<wchar_t>(val);
  return out != 0;
}

bool IsAutoPairNavigationOrResetKey(WPARAM wParam) {
  switch (wParam) {
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_ESCAPE:
    case VK_RETURN:
    case VK_DELETE:
    case VK_TAB:
      return true;
    default:
      return false;
  }
}

class CAutoPairEditSession : public CEditSession {
 public:
  enum Action { ACTION_DELETE_PAIR, ACTION_SKIP_CLOSE };

  CAutoPairEditSession(com_ptr<WeaselTSF> pTextService,
                       com_ptr<ITfContext> pContext,
                       Action action,
                       wchar_t expectedOpen,
                       wchar_t expectedClose,
                       bool applyChange)
      : CEditSession(pTextService, pContext),
        _action(action),
        _expectedOpen(expectedOpen),
        _expectedClose(expectedClose),
        _applyChange(applyChange),
        _matched(false) {}

  bool Matched() const { return _matched; }
  STDMETHODIMP DoEditSession(TfEditCookie ec);

 private:
  Action _action;
  wchar_t _expectedOpen;
  wchar_t _expectedClose;
  bool _applyChange;
  bool _matched;
};

STDMETHODIMP CAutoPairEditSession::DoEditSession(TfEditCookie ec) {
  TF_SELECTION tfSel = {};
  ULONG cFetched = 0;
  if (_pContext->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &tfSel, &cFetched) !=
          S_OK ||
      cFetched != 1 || tfSel.range == NULL) {
    return E_FAIL;
  }

  BOOL isEmpty = FALSE;
  if (FAILED(tfSel.range->IsEmpty(ec, &isEmpty)) || !isEmpty) {
    tfSel.range->Release();
    return S_OK;
  }

  com_ptr<ITfRange> pRange;
  if (FAILED(tfSel.range->Clone(&pRange)) || !pRange) {
    tfSel.range->Release();
    return E_FAIL;
  }

  if (_action == ACTION_DELETE_PAIR) {
    LONG shiftedLeft = 0;
    LONG shiftedRight = 0;
    pRange->ShiftStart(ec, -1, &shiftedLeft, NULL);
    pRange->ShiftEnd(ec, 1, &shiftedRight, NULL);
    if (shiftedLeft == -1 && shiftedRight == 1) {
      WCHAR buf[4] = {0};
      ULONG got = 0;
      if (pRange->GetText(ec, 0, buf, 2, &got) == S_OK && got == 2 &&
          buf[0] == _expectedOpen && buf[1] == _expectedClose) {
        _matched = true;
        if (_applyChange) {
          ScopedBoolFlag suppress(_pTextService->_SuppressAutoPairResetRef());
          if (SUCCEEDED(pRange->SetText(ec, 0, L"", 0))) {
            pRange->Collapse(ec, TF_ANCHOR_START);
            TF_SELECTION newSel = tfSel;
            newSel.range = pRange;
            _pContext->SetSelection(ec, 1, &newSel);
            _pTextService->_ClearAutoPairState();
          }
        }
      }
    }
  } else if (_action == ACTION_SKIP_CLOSE) {
    LONG shiftedRight = 0;
    pRange->ShiftEnd(ec, 1, &shiftedRight, NULL);
    if (shiftedRight == 1) {
      WCHAR buf[4] = {0};
      ULONG got = 0;
      if (pRange->GetText(ec, 0, buf, 1, &got) == S_OK && got == 1 &&
          buf[0] == _expectedClose) {
        _matched = true;
        if (_applyChange) {
          ScopedBoolFlag suppress(_pTextService->_SuppressAutoPairResetRef());
          pRange->Collapse(ec, TF_ANCHOR_END);
          TF_SELECTION newSel = tfSel;
          newSel.range = pRange;
          if (SUCCEEDED(_pContext->SetSelection(ec, 1, &newSel))) {
            _pTextService->_ClearAutoPairState();
          }
        }
      }
    }
  }

  tfSel.range->Release();
  return S_OK;
}
}  // namespace

void WeaselTSF::_UpdateAutoPairPairs(const std::wstring& hexSpec) {
  if (hexSpec == _autoPairPairsHex)
    return;
  _autoPairPairsHex = hexSpec;
  _autoPairPairs.clear();
  if (hexSpec.empty() || hexSpec.size() % 8 != 0)
    return;
  std::vector<std::pair<wchar_t, wchar_t>> parsed;
  parsed.reserve(hexSpec.size() / 8);
  for (size_t i = 0; i + 8 <= hexSpec.size(); i += 8) {
    wchar_t open = 0;
    wchar_t close = 0;
    if (!ParseHexCodePoint4(hexSpec, i, open) ||
        !ParseHexCodePoint4(hexSpec, i + 4, close)) {
      return;
    }
    parsed.emplace_back(open, close);
  }
  _autoPairPairs = std::move(parsed);
}

bool WeaselTSF::_FindAutoPairClose(wchar_t open, wchar_t& close) const {
  if (!_autoPairPairs.empty()) {
    for (const auto& pair : _autoPairPairs) {
      if (pair.first == open) {
        close = pair.second;
        return true;
      }
    }
    return false;
  }
  for (const auto& pair : kAutoPairs) {
    if (pair.open == open) {
      close = pair.close;
      return true;
    }
  }
  return false;
}

bool WeaselTSF::_MatchAutoPairClosingChar(WPARAM wParam,
                                          LPARAM lParam,
                                          wchar_t closeChar) {
  const wchar_t expectedAscii = ExpectedClosingKeyAscii(closeChar);
  if (!expectedAscii)
    return false;
  GetKeyboardState(_lpbKeyState);
  WCHAR chBuf[4] = {0};
  const UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
  const int len =
      ToUnicode(static_cast<UINT>(wParam), scanCode, _lpbKeyState, chBuf, 4, 4);
  return len == 1 && chBuf[0] == expectedAscii;
}

void WeaselTSF::_SetAutoPairState(wchar_t open, wchar_t close, bool isEmpty) {
  _autoPairOpen = open;
  _autoPairClose = close;
  _autoPairEmpty = isEmpty;
}

void WeaselTSF::_ClearAutoPairState() {
  _autoPairOpen = 0;
  _autoPairClose = 0;
  _autoPairEmpty = false;
}

BOOL WeaselTSF::_TryHandleAutoPairKeyDown(ITfContext* pContext,
                                          WPARAM wParam,
                                          LPARAM lParam,
                                          BOOL* pfEaten) {
  if (_autoPairClose == 0)
    return FALSE;

  if (!pContext || _status.composing || _IsComposing() || _status.ascii_mode ||
      _IsKeyboardDisabled() || (_isToOpenClose && !_IsKeyboardOpen()) ||
      !_autoPairAppEnabled || !IsWeaselAutoPairEnabled()) {
    if (_status.ascii_mode || !_autoPairAppEnabled ||
        !IsWeaselAutoPairEnabled()) {
      _ClearAutoPairState();
    }
    return FALSE;
  }

  if (wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT ||
      wParam == VK_CAPITAL) {
    return FALSE;
  }

  if ((GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000) ||
      (GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000) ||
      IsAutoPairNavigationOrResetKey(wParam)) {
    _ClearAutoPairState();
    return FALSE;
  }

  CAutoPairEditSession::Action action;
  if (wParam == VK_BACK && _autoPairEmpty) {
    action = CAutoPairEditSession::ACTION_DELETE_PAIR;
  } else if (_MatchAutoPairClosingChar(wParam, lParam, _autoPairClose)) {
    action = CAutoPairEditSession::ACTION_SKIP_CLOSE;
  } else {
    return FALSE;
  }

  com_ptr<CAutoPairEditSession> pSession;
  pSession.Attach(new CAutoPairEditSession(
      this, pContext, action, _autoPairOpen, _autoPairClose, true));
  HRESULT hrSession = E_FAIL;
  const HRESULT hrReq = pContext->RequestEditSession(
      _tfClientId, pSession, TF_ES_SYNC | TF_ES_READWRITE, &hrSession);
  if (hrReq == S_OK && hrSession == S_OK && pSession->Matched()) {
    *pfEaten = TRUE;
    return TRUE;
  }

  if (hrReq == TS_E_SYNCHRONOUS) {
    com_ptr<CAutoPairEditSession> pPeek;
    pPeek.Attach(new CAutoPairEditSession(this, pContext, action, _autoPairOpen,
                                          _autoPairClose, false));
    HRESULT hrPeekSession = E_FAIL;
    if (pContext->RequestEditSession(_tfClientId, pPeek,
                                     TF_ES_SYNC | TF_ES_READ,
                                     &hrPeekSession) == S_OK &&
        hrPeekSession == S_OK && pPeek->Matched()) {
      com_ptr<CAutoPairEditSession> pAsync;
      pAsync.Attach(new CAutoPairEditSession(
          this, pContext, action, _autoPairOpen, _autoPairClose, true));
      HRESULT hrAsyncSession = E_FAIL;
      pContext->RequestEditSession(_tfClientId, pAsync,
                                   TF_ES_ASYNCDONTCARE | TF_ES_READWRITE,
                                   &hrAsyncSession);
      *pfEaten = TRUE;
      return TRUE;
    }
  }

  _ClearAutoPairState();
  return FALSE;
}
