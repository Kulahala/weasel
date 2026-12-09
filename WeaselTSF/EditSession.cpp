#include "stdafx.h"
#include "WeaselTSF.h"
#include "CandidateList.h"
#include "ResponseParser.h"
#include <WeaselQuotePair.h>

STDMETHODIMP WeaselTSF::DoEditSession(TfEditCookie ec) {
  // get commit string from server
  std::wstring commit;
  weasel::Config config;
  auto context = std::make_shared<weasel::Context>();
  weasel::ResponseParser parser(&commit, context.get(), &_status, &config,
                                &_cand->style());

  bool ok = m_client.GetResponseData(std::ref(parser));

  _UpdateLanguageBar(_status);

  bool compositionEnded = false;
  if (ok && _status.composing) {
    _pendingUIContext = context;
    _pendingUIStatus = _status;
    _hasPendingUI = true;
  }
  if (ok) {
    _autoPairAppEnabled = config.auto_pair ? TRUE : FALSE;
    _UpdateAutoPairPairs(config.auto_pair_pairs);
    compositionEnded = false;
    if (!commit.empty()) {
      // For auto-selecting, commit and preedit can both exist.
      // Commit the old TSF composition. If Rime immediately has a new
      // preedit (top-word input), _EndComposition() drops the local pointer
      // synchronously, so the following state check starts a new TSF
      // composition instead of observing the old one.
      if (!_IsComposing()) {
        _StartComposition(_pEditSessionContext,
                          _fCUASWorkaroundEnabled && !config.inline_preedit);
      }
      wchar_t pairedClose = 0;
      std::wstring actualCommit = commit;
      const bool canAutoPair = !_status.composing && !_status.ascii_mode &&
                               _autoPairAppEnabled && IsWeaselAutoPairEnabled();
      bool doAutoPair = false;
      if (canAutoPair) {
        doAutoPair = weasel::PrepareQuotePair(config.quote_key, actualCommit,
                                              pairedClose);
        if (!doAutoPair &&
            _FindAutoPairClose(actualCommit.back(), pairedClose)) {
          doAutoPair = true;
          actualCommit.push_back(pairedClose);
        }
      }
      const wchar_t pairedOpen =
          doAutoPair ? actualCommit[actualCommit.size() - 2] : 0;
      if (!doAutoPair)
        _ClearAutoPairEmpty();
      _InsertText(_pEditSessionContext, actualCommit);
      // Keep the candidate UI alive while the replacement composition is
      // being created; otherwise the key-down path destroys the old window
      // and the new one cannot be positioned until key-up.
      _EndComposition(_pEditSessionContext, false, !_status.composing,
                      doAutoPair ? 1 : 0, pairedOpen, pairedClose);
      compositionEnded = true;
      _committed = TRUE;
    } else {
      _committed = FALSE;
    }
    if (_status.composing && (compositionEnded || !_IsComposing())) {
      _StartComposition(_pEditSessionContext,
                        _fCUASWorkaroundEnabled && !config.inline_preedit);
    } else if (!_status.composing && _IsComposing()) {
      _EndComposition(_pEditSessionContext, true);
    }
    if (_IsComposing() && config.inline_preedit) {
      _ShowInlinePreedit(_pEditSessionContext, context);
    }
  }

  // For a normal update, position the panel before publishing new candidates.
  // After a commit, the replacement composition's extent session flushes the
  // pending UI from _SetCompositionPosition().
  if (ok && _IsComposing() && !compositionEnded)
    _UpdateCompositionWindow(_pEditSessionContext);

  // Wait for the current composition's real text extent before painting new
  // candidates. This avoids one frame at the previous caret position.
  if (!(_status.composing && _IsComposing())) {
    _UpdateUI(*context, _status);
  }

  return TRUE;
}
