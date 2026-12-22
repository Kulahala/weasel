#pragma once
#include "WeaselDictionaryUpdate.h"
#include "WeaselPublicShadowMigration.h"
#include <rime_api.h>
#include <WeaselConstants.h>
#include <WeaselIPC.h>

namespace weasel::dictionary_update {

inline int RunKnownShadowMigration(bool preserve_update_badge = false) {
  using namespace public_dictionary;
  const bool zh = PRIMARYLANGID(get_language_id()) == LANG_CHINESE;
  const auto message = [&](const wchar_t* chinese, const wchar_t* english,
                           UINT flags = MB_OK | MB_ICONINFORMATION) {
    return MessageBoxW(nullptr, zh ? chinese : english,
                       zh ? L"\u96fe\u51c7\u516c\u5171\u8bcd\u5e93"
                          : L"Rime Ice public dictionaries",
                       flags);
  };
  auto installed = WeaselSharedDataPath();
  const auto profile = WeaselUserDataPath();
  const auto manifest = installed / "rime-ice-public-tables.txt";
  try {
    const auto upstream_state = Check(manifest);
    if (upstream_state != State::kLatest &&
        !(preserve_update_badge && upstream_state == State::kAvailable)) {
      message(
          L"\u65e0\u6cd5\u786e\u8ba4\u5df2\u5b89\u88c5\u7684\u516c\u5171"
          L"\u8bcd\u5e93\u662f\u4e0a\u6e38\u6700\u65b0\u7248\u3002"
          L"\u672c\u6b21\u4e0d\u4fee\u6539\u4efb\u4f55\u6587\u4ef6\u3002",
          L"The bundled tables could not be confirmed current. No files "
          L"were changed.");
      return 1;
    }
    std::ifstream stream(manifest);
    const auto baseline = ReadBaseline(stream);
    const auto changes =
        PlanShadowMigration(installed, profile, baseline, kKnownLegacy);
    if (changes.empty()) {
      message(
          L"\u6ca1\u6709\u9700\u8981\u66ff\u6362\u7684\u5df2\u8bc6\u522b"
          L"\u65e7\u516c\u5171\u8bcd\u5e93\u3002",
          L"No recognized older public overrides need migration.");
      return 0;
    }
    if (message(L"\u4ec5\u66ff\u6362\u4e0e\u5df2\u9a8c\u8bc1\u4e0a\u6e38"
                L"\u65e7\u7248\u5b8c\u5168\u4e00\u81f4\u7684\u516c\u5171"
                L"\u8bcd\u8868\uff0c\u5e76\u91cd\u65b0\u90e8\u7f72\u3002"
                L"\u4e0d\u8986\u76d6\u4e2a\u4eba\u8bcd\u5e93\u6216\u8bbe"
                L"\u7f6e\u3002\u662f\u5426\u7ee7\u7eed\uff1f",
                L"Retire only recognized official public overrides to a "
                L"private backup. Use the "
                L"verified current bundled tables and redeploy? Personal "
                L"dictionaries and settings are not replaced.",
                MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
      return 0;
    const auto journal_root = WeaselPublicShadowJournalRoot();
    Require(!journal_root.empty(), "missing private journal directory");
    NoReparse(journal_root);
    manual_update::File lock(
        CreateMutexW(nullptr, TRUE, L"WeaselDeployerMutex"), CloseHandle);
    Require(lock && GetLastError() != ERROR_ALREADY_EXISTS, "workspace busy");
    // Detect orphaned transactions before making any additional changes.
    fs::create_directories(journal_root);
    Require(PendingShadowTransactions(journal_root, profile).empty(),
            "unfinished public shadow transaction");
    // The confirmed plan is rechecked by ApplyShadowMigration immediately
    // before each write; no unrecognized overrides can be added to the plan.
    weasel::Client client;
    if (!client.Connect() || !client.StartMaintenance(true))
      return 1;
    const auto resume = [&] {
      lock.reset();
      return client.Connect() && client.EndMaintenance();
    };
    const auto deploy = [&] {
      RIME_STRUCT(RimeTraits, traits);
      const auto shared = wtou8(installed.wstring());
      const auto user = wtou8(profile.wstring());
      traits.shared_data_dir = shared.c_str();
      traits.prebuilt_data_dir = traits.shared_data_dir;
      traits.user_data_dir = user.c_str();
      traits.app_name = "rime.weasel";
      traits.distribution_name = "Weasel";
      traits.distribution_code_name = WEASEL_CODE_NAME;
      traits.distribution_version = WEASEL_PRODUCT_VERSION;
      auto* api = rime_get_api();
      api->setup(&traits);
      api->deployer_initialize(nullptr);
      return bool(api->deploy()) &&
             bool(api->deploy_config_file("weasel.yaml", "config_version"));
    };
    const auto journal =
        journal_root / (std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64()));
    bool success = false;
    try {
      success = ApplyShadowMigration(profile, journal, changes, deploy);
    } catch (...) {
      resume();
      throw;
    }
    Require(resume(), "server did not acknowledge resuming");
    if (success) {
      if (!preserve_update_badge && upstream_state == State::kLatest)
        update_status::Publish(State::kLatest, update_status::kDictionaryValue);
      if (preserve_update_badge) {
        update_status::Publish(State::kAvailable,
                               update_status::kDictionaryValue);
        message(
            L"\u65e7\u516c\u5171\u8986\u76d6\u8bcd\u8868\u5df2\u5907\u4efd"
            L"\u3002"
            L"\u53ef\u91cd\u65b0\u70b9\u51fb\u66f4\u65b0\u4e0b\u8f7d\u4e0a"
            L"\u6e38\u8bcd\u5e93\u3002",
            L"The public overrides were retired. Select Update again to "
            L"download current upstream tables.");
      } else {
        message(L"\u516c\u5171\u8bcd\u5e93\u5df2\u91cd\u65b0\u90e8\u7f72\u3002",
                L"The recognized public overrides were backed up, and the "
                L"current bundled tables are active.");
      }
      return 0;
    }
    message(
        L"\u90e8\u7f72\u5931\u8d25\uff0c\u5df2\u6062\u590d\u65e7\u8bcd"
        L"\u8868\u3002",
        L"Deployment failed; the previous tables were restored.");
    return 1;
  } catch (const std::exception& e) {
    const auto detail = manual_update::WideAscii(e.what());
    message(
        (std::wstring(L"\u672a\u5b8c\u6210\u8bcd\u5e93\u8fc1\u79fb\uff1a") +
         detail)
            .c_str(),
        (std::wstring(L"Public dictionary migration not completed: ") + detail)
            .c_str(),
        MB_OK | MB_ICONWARNING);
    return 1;
  }
}
}  // namespace weasel::dictionary_update
