# Native Windows update notifications

The Windows SDK adapter lives in `include/WeaselUpdateToast.h`; the installer-side sender contract is in `include/WeaselUpdateToastIdentity.h`.
The adapter and installed sender are separate from update checking and downloading. No direct installer link, update feed URL, arbitrary path, or system settings is accepted by the activation callback.

## Delivery and activation

- Call `SubmitUpdateToast` on a worker thread in the non-elevated interactive user session. It resolves system WinRT exports lazily and doesn't add a Windows App SDK dependency. Unsupported runtime, missing sender identity, and API failures return `kUnavailable`; Windows disabling the sender's notifications returns `kDisabled`. `kSubmitted` means the OS accepted the request, not that it appeared. Focus/Do Not Disturb and history are controlled by Windows.
- An automatic check shows only an available update; its errors and no-update results stay silent. A manual check sends available, latest, or failed and must retain the result in a non-modal tray status/menu item in each case. This covers disabled notifications as well as a banner accepted but suppressed by Windows.
- The dedicated shortcut under Common Programs stores the fixed `PKEY_AppUserModel_ID` and activator CLSID. The installer registers the actual COM local server for that CLSID in both registry views; the helper's installed executable path is derived from its module, never from a caller argument. Registration is optional for the installer, Windows 8.1 remains supported without this sender, and an existing non-owned shortcut/registration is not overwritten. Upgrade removes the old owned identity while its executable still exists and registers the new installed path.
- Windows COM launches a bounded helper via the pre-UI `-Embedding` path. The callback accepts just the fixed AUMID, `view-update-v1` token, and no user input, and opens the fixed HTTPS GitHub Releases page. Only an available-update toast includes a **查看更新** button. This does not run WeaselServer, restart the input method, download or install anything. Standard installation and uninstall do not visit the release page.

## Event routing and future in-app install UX

Route every update result through one policy: manual checking, available, latest and error; automatic available, errors and any permission prompt; and tray/Start Menu command entry points. Remove duplicate legacy result dialogs and the legacy release notes WebView on passive paths. Retain explicit install progress, user cancellation, and errors that follow an intentional install action. Do not use legacy `WeaselServer.exe /update` for toast activation: its startup route can shut down the current server before a check.

A later in-app `安装更新` action should be a separate typed activation token whose only effect is one fixed message to the current user's existing server. An exact allowlisted custom URI could forward the same fixed signal; do not pass paths or arguments from URI fields to an installer. Re-check that the offered trusted-channel version is newer and any staged artifact is the correct verified version before initiating the installer flow. If the server cannot be reached, report a non-destructive failure or open the release page, no restart to show update results.

## Validation

The dedicated workflow compiles the adapter and helper on x64/x86 with the Windows SDK, tests the no-registration/failure policy and typed activation filter, and parses all three generated XML fixtures offline. `test/TestWeaselUpgrade.ps1` additionally checks the actual installed shortcut, CLSID/COM paths, relocated upgrade and uninstall on a disposable Windows CI runner. It takes optional `-PreviousInstaller <verified local .exe>` to exercise an earlier build without notification identity; the test does not fetch or trust a release asset itself.

Before shipping: run an installed Win11 interactive acceptance for manual update/latest/error and automatic update, one visible result, notification history after the sender exits, click-to-browser without installer/restart, notification settings disabled, and Do Not Disturb. CI does not assert visible notifications or click a release link.

Primary references: [desktop sender identity](https://learn.microsoft.com/en-us/windows/win32/shell/enable-desktop-toast-with-appusermodelid), [COM notification activation](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/win32_tile_badge_notif/respond-to-toast-activations), [notification setting](https://learn.microsoft.com/en-us/uwp/api/windows.ui.notifications.toastnotifier.setting?view=winrt-26100), [Microsoft Windows SDK sample](https://github.com/microsoft/Windows-classic-samples/tree/main/Samples/DesktopToasts/CPP).
