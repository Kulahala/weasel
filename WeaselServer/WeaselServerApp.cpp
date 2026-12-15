#include "stdafx.h"
#include "WeaselServerApp.h"
#include <atomic>
#include <ctime>
#include <filesystem>
#include <thread>
#include <WeaselGameUpdateDeferral.h>
#include <WeaselManualUpdatePolicy.h>
#include <WeaselPassiveUpdate.h>
#include <WeaselUpdateToast.h>

namespace {

SRWLOCK g_update_handler_lock = SRWLOCK_INIT;
const RimeWithWeaselHandler* g_update_handler = nullptr;
WeaselTrayIcon* g_update_tray = nullptr;
ULONGLONG g_last_available_notice = 0;
std::atomic<bool> g_update_fallback_open{false};

// Only explicit checks get a dialog if Windows rejects the toast. The
// separate thread keeps the input IPC and the update worker responsive.
void ShowManualUpdateFallback(
    weasel::update_toast::CheckResult result) noexcept {
  if (g_update_fallback_open.exchange(true))
    return;
  try {
    std::thread([result] {
      try {
        using weasel::update_toast::CheckResult;
        const bool available = result == CheckResult::kUpdateAvailable;
        const wchar_t* detail = available
                                    ? L"\u6253\u5f00\u53d1\u5e03\u9875\u67e5"
                                      L"\u770b\u66f4\u65b0\u5417\uff1f"
                                    : weasel::update_toast::TitleFor(result);
        const int button = ::MessageBoxW(
            nullptr, detail, weasel::update_toast::TitleFor(result),
            MB_ICONINFORMATION | MB_SETFOREGROUND |
                (available ? MB_YESNO | MB_DEFBUTTON2 : MB_OK));
        if (available && button == IDYES)
          ::ShellExecuteW(nullptr, L"open",
                          weasel::update_toast::sender::kReleasePage, nullptr,
                          nullptr, SW_SHOWNORMAL);
      } catch (...) {
        LOG(WARNING) << "Update fallback failed";
      }
      g_update_fallback_open.store(false);
    }).detach();
  } catch (...) {
    g_update_fallback_open.store(false);
    LOG(WARNING) << "Update fallback could not start";
  }
}

void __cdecl PublishUpdateResult(weasel_update::PassiveOutcome outcome,
                                 weasel_update::PassiveOrigin origin,
                                 const char*) noexcept {
  using weasel::update_toast::CheckOrigin;
  using weasel::update_toast::CheckResult;
  const bool manual = origin == weasel_update::PassiveOrigin::Manual;
  const auto result = outcome == weasel_update::PassiveOutcome::Available
                          ? CheckResult::kUpdateAvailable
                      : outcome == weasel_update::PassiveOutcome::Latest
                          ? CheckResult::kUpToDate
                          : CheckResult::kFailed;
  if (!manual && result != CheckResult::kUpdateAvailable)
    return;

  bool submit = true;
  ::AcquireSRWLockExclusive(&g_update_handler_lock);
  if (g_update_tray)
    g_update_tray->SetUpdateResult(result, manual);
  if (result == CheckResult::kUpdateAvailable) {
    const ULONGLONG now = ::GetTickCount64();
    submit = manual || !g_last_available_notice ||
             now - g_last_available_notice >= 5000;
    if (submit)
      g_last_available_notice = now;
  }
  ::ReleaseSRWLockExclusive(&g_update_handler_lock);

  if (!submit)
    return;
  const auto check_origin =
      manual ? CheckOrigin::kManual : CheckOrigin::kAutomatic;
  auto delivery = weasel::update_toast::Delivery::kUnavailable;
  const char* stage = "exception";
  try {
    delivery = weasel::update_toast::SubmitUpdateToast(check_origin, result,
                                                       true, &stage);
  } catch (...) {
    stage = "exception";
  }
  LOG(INFO) << "Update result: origin=" << static_cast<int>(check_origin)
            << ", outcome=" << static_cast<int>(result) << ", toast=" << stage;
  if (weasel::update_toast::NeedsManualFallback(check_origin, delivery))
    ShowManualUpdateFallback(result);
}

// WinSparkle invokes the hook off the server thread. Copy the game names
// before enumerating processes and never call librime from this thread.
int __cdecl DeferAutomaticUpdate() {
  std::vector<std::wstring> game_names;
  ::AcquireSRWLockShared(&g_update_handler_lock);
  try {
    if (g_update_handler)
      game_names = g_update_handler->GetUpdateGameNames();
  } catch (...) {
    ::ReleaseSRWLockShared(&g_update_handler_lock);
    return 1;
  }
  ::ReleaseSRWLockShared(&g_update_handler_lock);
  return weasel_update::IsGameProcessRunning(game_names) ? 1 : 0;
}

class WinSparkleSession {
 public:
  WinSparkleSession(const RimeWithWeaselHandler* handler,
                    WeaselTrayIcon* tray) {
    const HMODULE module = ::GetModuleHandleW(L"WinSparkle.dll");
    defer_ = weasel_update::ResolveAutomaticUpdateDeferral(module);
    passive_ = weasel_update::ResolvePassiveResultCallbackSetter(module);
    if (!defer_ || !passive_ ||
        !weasel_update::ResolvePassiveCheckStarter(module)) {
      // A mismatched DLL must not restore the old modal updater.
      passive_ = nullptr;
      LOG(WARNING) << "Passive update checks require the bundled WinSparkle.";
      return;
    }
    ::AcquireSRWLockExclusive(&g_update_handler_lock);
    g_update_handler = handler;
    g_update_tray = tray;
    ::ReleaseSRWLockExclusive(&g_update_handler_lock);
    defer_(DeferAutomaticUpdate);
    passive_(PublishUpdateResult);
    win_sparkle_init();
  }

  ~WinSparkleSession() {
    if (!passive_)
      return;
    win_sparkle_cleanup();
    passive_(nullptr);
    defer_(nullptr);
    ::AcquireSRWLockExclusive(&g_update_handler_lock);
    g_update_tray = nullptr;
    g_update_handler = nullptr;
    ::ReleaseSRWLockExclusive(&g_update_handler_lock);
  }

 private:
  weasel_update::SetAutomaticUpdateDeferral defer_ = nullptr;
  weasel_update::SetPassiveResultCallback passive_ = nullptr;
};

}  // namespace

WeaselServerApp::WeaselServerApp()
    : m_handler(std::make_unique<RimeWithWeaselHandler>(&m_ui)),
      tray_icon(m_ui) {
  // m_handler.reset(new RimeWithWeaselHandler(&m_ui));
  LOG(INFO) << "WeaselServerApp constructed";
  m_server.SetRequestHandler(m_handler.get());
  SetupMenuHandlers();
}

WeaselServerApp::~WeaselServerApp() {}

int WeaselServerApp::Run(bool check_updates) {
  LOG(INFO) << "starting IPC server window";
  if (!m_server.Start()) {
    LOG(ERROR) << "failed to start IPC server window";
    return -1;
  }
  LOG(INFO) << "IPC server window started";
  weasel::update_status::Publish(weasel::update_status::State::kNotChecked);

  std::wstring update_channel{};
  const bool is_testing =
      (RegGetStringValue(HKEY_CURRENT_USER, L"Software\\Rime\\Weasel",
                         L"UpdateChannel", update_channel) == ERROR_SUCCESS &&
       update_channel == L"testing");
  win_sparkle_set_appcast_url(appcast_url_for_channel(is_testing));
  win_sparkle_set_registry_path("Software\\Rime\\Weasel\\Updates");
  if (GetThreadUILanguage() ==
      MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL))
    win_sparkle_set_lang("zh-TW");
  else if (GetThreadUILanguage() ==
           MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED))
    win_sparkle_set_lang("zh-CN");
  else
    win_sparkle_set_lang("en");
  LOG(INFO) << "creating candidate UI";
  if (!m_ui.Create(m_server.GetHWnd())) {
    LOG(ERROR) << "failed to create candidate UI";
    return -1;
  }
  LOG(INFO) << "candidate UI created";

  LOG(INFO) << "initializing Rime handler";
  m_handler->Initialize();
  LOG(INFO) << "Rime handler initialized";
  m_handler->OnUpdateUI([this]() { tray_icon.RequestRefresh(); });

  LOG(INFO) << "creating tray icon";
  if (!tray_icon.Create(m_server.GetHWnd()))
    LOG(ERROR) << "failed to create tray icon";
  else
    LOG(INFO) << "tray icon created";
  m_server.SetTrayRefreshCallback([this]() { tray_icon.ApplyRefresh(); });
  tray_icon.RequestRefresh();
  auto update_session =
      std::make_unique<WinSparkleSession>(m_handler.get(), &tray_icon);
  if (check_updates)
    CheckForUpdate();

  const fs::path dir = install_dir();
  const ULONGLONG boot_tick = GetTickCount64();
  m_server.SetPeriodicTimerCallback(
      60000, [dir, boot_tick, last_webdav_attempt = 0ULL,
              last_rules_attempt = 0ULL]() mutable {
        const ULONGLONG now_tick = GetTickCount64();
        if (now_tick - boot_tick < 30000ULL) {
          return;
        }
        const int64_t now_unix = static_cast<int64_t>(std::time(nullptr));

        if (IsWeaselWebDavEnabled()) {
          const int64_t interval_sec =
              static_cast<int64_t>(GetWeaselWebDavIntervalHours()) * 3600;
          const int64_t last_sync = GetWeaselWebDavLastSyncTime();
          if ((last_sync <= 0 || now_unix - last_sync >= interval_sec) &&
              (last_webdav_attempt == 0 ||
               now_tick - last_webdav_attempt >= 600000ULL)) {
            HANDLE hMutex = ::OpenMutexW(SYNCHRONIZE, FALSE,
                                         L"WeaselDeployerExclusiveMutex");
            if (hMutex) {
              ::CloseHandle(hMutex);
            } else {
              last_webdav_attempt = now_tick;
              execute(dir / L"WeaselDeployer.exe", L"/webdav-sync");
              return;
            }
          }
        }

        if (IsWeaselAutoPairRulesSyncEnabled() &&
            now_tick - boot_tick >= 45000ULL) {
          const int64_t last_rules_sync = GetWeaselAutoPairRulesLastSyncTime();
          if ((last_rules_sync <= 0 ||
               now_unix - last_rules_sync >= 24LL * 3600LL) &&
              (last_rules_attempt == 0 ||
               now_tick - last_rules_attempt >= 1800000ULL)) {
            HANDLE hMutex = ::OpenMutexW(SYNCHRONIZE, FALSE,
                                         L"WeaselDeployerExclusiveMutex");
            if (hMutex) {
              ::CloseHandle(hMutex);
            } else {
              last_rules_attempt = now_tick;
              execute(dir / L"WeaselDeployer.exe", L"/rules-sync");
            }
          }
        }
      });

  LOG(INFO) << "entering IPC message loop";
  int ret = m_server.Run();
  LOG(INFO) << "IPC message loop returned: " << ret;

  update_session.reset();
  tray_icon.DisableRefresh();
  m_handler->Finalize();
  m_ui.Destroy();
  tray_icon.RemoveIcon();

  return ret;
}

bool WeaselServerApp::CheckForUpdate() {
  if (!tray_icon.BeginUpdateCheck())
    return true;
  LOG(INFO) << "Manual update check accepted";
  std::wstring channel{};
  const bool is_testing =
      (RegGetStringValue(HKEY_CURRENT_USER, L"Software\\Rime\\Weasel",
                         L"UpdateChannel", channel) == ERROR_SUCCESS &&
       channel == L"testing");
  win_sparkle_set_appcast_url(appcast_url_for_channel(is_testing));
  auto start = weasel_update::ResolvePassiveCheckStarter(
      ::GetModuleHandleW(L"WinSparkle.dll"));
  if (!start || !start()) {
    constexpr auto failed = weasel::update_toast::CheckResult::kFailed;
    tray_icon.SetUpdateResult(failed);
    LOG(WARNING) << "Manual update check could not start";
    ShowManualUpdateFallback(failed);
  }
  return true;
}

void WeaselServerApp::SetupMenuHandlers() {
  std::filesystem::path dir = install_dir();
  m_server.AddMenuHandler(ID_WEASELTRAY_QUIT,
                          [this] { return m_server.Stop() == 0; });
  m_server.AddMenuHandler(ID_WEASELTRAY_DEPLOY,
                          std::bind(execute, dir / L"WeaselDeployer.exe",
                                    std::wstring(L"/deploy")));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_SETTINGS,
      std::bind(execute, dir / L"WeaselDeployer.exe", std::wstring()));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_DICT_MANAGEMENT,
      std::bind(execute, dir / L"WeaselDeployer.exe", std::wstring(L"/dict")));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_SYNC,
      std::bind(execute, dir / L"WeaselDeployer.exe", std::wstring(L"/sync")));
  m_server.AddMenuHandler(ID_WEASELTRAY_WEBDAV_SETTINGS,
                          std::bind(execute, dir / L"WeaselDeployer.exe",
                                    std::wstring(L"/webdav")));
  m_server.AddMenuHandler(ID_WEASELTRAY_WIKI,
                          std::bind(open, L"https://rime.im/docs/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_HOMEPAGE,
                          std::bind(open, L"https://rime.im/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_FORUM,
                          std::bind(open, L"https://rime.im/discuss/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_CHECKUPDATE,
                          [this] { return CheckForUpdate(); });
  m_server.AddMenuHandler(WeaselTrayIcon::kViewUpdateMenuId, [] {
    return open(weasel::update_toast::sender::kReleasePage);
  });
  m_server.AddMenuHandler(
      weasel::manual_update::kDownloadUpdateMenuId, [this, dir] {
        std::wstring args = L"/download-stable-update";
        for (const auto& game : m_handler->GetUpdateGameNames()) {
          if (weasel::manual_update::SafeGameExecutable(game))
            args += L" \"" + game + L"\"";
        }
        ::AllowSetForegroundWindow(ASFW_ANY);
        return execute(dir / L"WeaselDeployer.exe", args);
      });
  m_server.AddMenuHandler(ID_WEASELTRAY_INSTALLDIR, std::bind(explore, dir));
  m_server.AddMenuHandler(ID_WEASELTRAY_USERCONFIG,
                          std::bind(explore, WeaselUserDataPath()));
  m_server.AddMenuHandler(ID_WEASELTRAY_LOGDIR,
                          std::bind(explore, WeaselLogPath()));
}
