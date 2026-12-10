#include <WeaselAutomaticUpdatePolicy.h>

#include <cstdlib>
#include <iostream>

#ifdef _WIN32
#include <WeaselGameUpdateDeferral.h>
#include <winsparkle.h>

#include <map>
#endif

namespace {

void Require(bool ok, const char* reason) {
  if (!ok) {
    std::cerr << reason << '\n';
    std::exit(1);
  }
}

void CheckTimingPolicy() {
  constexpr std::time_t last_check = 4000;
  constexpr unsigned interval = 86400;
  constexpr std::time_t due = last_check + interval;

  bool playing = true;
  bool deferred_in_flight = false;
  int scans = 0;
  int fetches = 0;
  const auto query_game = [&] {
    ++scans;
    return playing;
  };
  const auto fetch = [&] {
    ++fetches;
    return !weasel_update::ShouldDeferAvailableUpdate(true, true, [&] {
      ++scans;
      return deferred_in_flight;
    });
  };
  const auto tick = [&](bool enabled, std::time_t now) {
    return weasel_update::AutomaticCheckDelay(enabled, now, last_check,
                                              interval, query_game, fetch);
  };

  Require(tick(false, due) == 3600 && !scans && !fetches,
          "Opt-out must not scan or fetch");
  Require(tick(true, due - 30) == 30 && !scans && !fetches,
          "No game scan until an automatic check is due");
  Require(tick(true, due) == 3600 && scans == 1 && !fetches,
          "Active game should defer an overdue check for an hour");
  Require(tick(true, due + 3600) == 3600 && scans == 2 && !fetches,
          "Game still running should postpone another hour");
  playing = false;
  Require(tick(true, due + 7200) == interval && scans == 4 && fetches == 1,
          "Game close should let the next check finish normally");
  deferred_in_flight = true;
  Require(tick(true, due + 7200) == 3600 && scans == 6 && fetches == 2,
          "Game launched during fetch should also trigger an hourly retry");
  playing = true;
  Require(!weasel_update::ShouldDeferAvailableUpdate(false, true, query_game) &&
              scans == 6,
          "Manual check must not query or be postponed by game state");
  Require(!weasel_update::ShouldDeferAvailableUpdate(true, false, query_game) &&
              scans == 6,
          "Automatic check should not rescan if no update would be shown");
}

#ifdef _WIN32
HANDLE check_entered = nullptr;

int __cdecl BlockAutomaticCheck() {
  ::SetEvent(check_entered);
  return 1;
}

void CheckWindowsIntegration() {
  using Options = std::map<std::string, bool>;
  Require(
      !weasel_update::IsGameModeEnabled(Options{{"game_mode", false}}) &&
          !weasel_update::IsGameModeEnabled(Options{{"ascii_mode", true}}) &&
          weasel_update::IsGameModeEnabled(Options{{"game_mode", true}}),
      "Game recognition should only use enabled game_mode settings");

  wchar_t path[MAX_PATH] = {};
  const DWORD len = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
  Require(len && len < MAX_PATH, "Cannot find the current test process");
  std::wstring self(path, len);
  self.erase(0, self.find_last_of(L"\\") + 1);
  Require(weasel_update::IsGameProcessRunning({self}),
          "The exact current-session process should match");
  Require(!weasel_update::IsGameProcessRunning({L"prefix-" + self}),
          "A process with only a partial name match must not postpone updates");

  const auto set_deferral = weasel_update::ResolveAutomaticUpdateDeferral(
      ::GetModuleHandleW(L"WinSparkle.dll"));
  Require(set_deferral != nullptr,
          "Bundled DLL is missing the deferral export");
  check_entered = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  Require(check_entered != nullptr, "Cannot create the test event");

  const auto registry_path = "Software\\Rime\\Weasel\\DeferralSmoke-" +
                             std::to_string(::GetCurrentProcessId());
  win_sparkle_set_registry_path(registry_path.c_str());
  win_sparkle_set_automatic_check_for_updates(1);
  const auto last_check = win_sparkle_get_last_check_time();
  set_deferral(BlockAutomaticCheck);
  win_sparkle_init();
  const bool queried =
      ::WaitForSingleObject(check_entered, 5000) == WAIT_OBJECT_0;
  const bool preserved = win_sparkle_get_last_check_time() == last_check;
  win_sparkle_cleanup();
  set_deferral(nullptr);
  ::CloseHandle(check_entered);
  ::RegDeleteTreeA(HKEY_CURRENT_USER, registry_path.c_str());
  Require(queried, "Real WinSparkle did not consult the game guard when due");
  Require(preserved, "Deferred check must not change LastCheckTime");
}
#endif

}  // namespace

int main() {
  CheckTimingPolicy();
#ifdef _WIN32
  CheckWindowsIntegration();
#endif
  std::cout << "Automatic update deferral checks passed.\n";
}
