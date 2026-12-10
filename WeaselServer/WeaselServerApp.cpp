#include "stdafx.h"
#include "WeaselServerApp.h"
#include <ctime>
#include <filesystem>
#include <WeaselGameUpdateDeferral.h>

namespace {

SRWLOCK g_update_handler_lock = SRWLOCK_INIT;
const RimeWithWeaselHandler* g_update_handler = nullptr;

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
  explicit WinSparkleSession(const RimeWithWeaselHandler* handler)
      : setter_(weasel_update::ResolveAutomaticUpdateDeferral(
            ::GetModuleHandleW(L"WinSparkle.dll"))) {
    if (setter_) {
      ::AcquireSRWLockExclusive(&g_update_handler_lock);
      g_update_handler = handler;
      ::ReleaseSRWLockExclusive(&g_update_handler_lock);
      setter_(DeferAutomaticUpdate);
    }
    win_sparkle_init();
  }

  ~WinSparkleSession() {
    win_sparkle_cleanup();
    if (setter_) {
      setter_(nullptr);
      ::AcquireSRWLockExclusive(&g_update_handler_lock);
      g_update_handler = nullptr;
      ::ReleaseSRWLockExclusive(&g_update_handler_lock);
    }
  }

 private:
  weasel_update::SetAutomaticUpdateDeferral const setter_;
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

int WeaselServerApp::Run() {
  LOG(INFO) << "starting IPC server window";
  if (!m_server.Start()) {
    LOG(ERROR) << "failed to start IPC server window";
    return -1;
  }
  LOG(INFO) << "IPC server window started";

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
  const WinSparkleSession update_session(m_handler.get());
  m_handler->OnUpdateUI([this]() { tray_icon.RequestRefresh(); });

  LOG(INFO) << "creating tray icon";
  if (!tray_icon.Create(m_server.GetHWnd()))
    LOG(ERROR) << "failed to create tray icon";
  else
    LOG(INFO) << "tray icon created";
  m_server.SetTrayRefreshCallback([this]() { tray_icon.ApplyRefresh(); });
  tray_icon.RequestRefresh();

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

  tray_icon.DisableRefresh();
  m_handler->Finalize();
  m_ui.Destroy();
  tray_icon.RemoveIcon();

  return ret;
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
  m_server.AddMenuHandler(ID_WEASELTRAY_CHECKUPDATE, check_update);
  m_server.AddMenuHandler(ID_WEASELTRAY_INSTALLDIR, std::bind(explore, dir));
  m_server.AddMenuHandler(ID_WEASELTRAY_USERCONFIG,
                          std::bind(explore, WeaselUserDataPath()));
  m_server.AddMenuHandler(ID_WEASELTRAY_LOGDIR,
                          std::bind(explore, WeaselLogPath()));
}
