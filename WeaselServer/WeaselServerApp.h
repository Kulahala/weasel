#pragma once

#include "resource.h"
#include <resource.h>
#include <WeaselIPC.h>
#include <WeaselUI.h>
#include <RimeWithWeasel.h>
#include <WeaselUtility.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <winsparkle.h>

#include "WeaselTrayIcon.h"

namespace fs = std::filesystem;

class WeaselServerApp {
 public:
  static bool execute(const fs::path& cmd, const std::wstring& args) {
    const bool is_deployer = cmd.filename().wstring() == L"WeaselDeployer.exe";
    const int show = is_deployer ? SW_HIDE : SW_SHOWNORMAL;
    if (is_deployer && (args.empty() || args == L"/webdav" ||
                        args == L"/dict" || args == L"/install")) {
      ::AllowSetForegroundWindow(ASFW_ANY);
    }
    return (uintptr_t)ShellExecuteW(NULL, NULL, cmd.c_str(), args.c_str(), NULL,
                                    show) > 32;
  }

  static bool explore(const fs::path& path) {
    std::wstring quoted_path(L"\"" + path.wstring() + L"\"");
    return (uintptr_t)ShellExecuteW(NULL, L"explore", quoted_path.c_str(), NULL,
                                    NULL, SW_SHOWNORMAL) > 32;
  }

  static bool open(const fs::path& path) {
    return (uintptr_t)ShellExecuteW(NULL, L"open", path.c_str(), NULL, NULL,
                                    SW_SHOWNORMAL) > 32;
  }

  static const char* appcast_url_for_channel(bool testing) {
    return testing ? "https://raw.githubusercontent.com/Kulahala/weasel/master/"
                     "update/testing-appcast.xml"
                   : "https://raw.githubusercontent.com/Kulahala/weasel/master/"
                     "update/appcast.xml";
  }

  static bool check_update() {
    std::wstring channel{};
    auto ret = RegGetStringValue(HKEY_CURRENT_USER, L"Software\\Rime\\Weasel",
                                 L"UpdateChannel", channel);
    const bool is_testing = (!ret && channel == L"testing");
    win_sparkle_set_appcast_url(appcast_url_for_channel(is_testing));
    win_sparkle_check_update_with_ui();
    return true;
  }

  static fs::path install_dir() {
    WCHAR exe_path[MAX_PATH] = {0};
    GetModuleFileNameW(GetModuleHandle(NULL), exe_path, _countof(exe_path));
    return fs::path(exe_path).remove_filename();
  }

 public:
  WeaselServerApp();
  ~WeaselServerApp();
  int Run();

 protected:
  void SetupMenuHandlers();

  weasel::Server m_server;
  weasel::UI m_ui;
  WeaselTrayIcon tray_icon;
  std::unique_ptr<RimeWithWeaselHandler> m_handler;
};
