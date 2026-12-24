#pragma once
#include "WeaselDictionaryUpdate.h"
#include "WeaselPublicShadowMigration.h"
#include <rime_api.h>
#include <WeaselConstants.h>
#include <WeaselIPC.h>

namespace weasel::dictionary_update {

inline bool RunKnownShadowMigration(
    const public_dictionary::fs::path& installed,
    const public_dictionary::fs::path& profile,
    const std::vector<public_dictionary::ShadowChange>& changes) {
  using namespace public_dictionary;
  const auto journal_root = WeaselPublicShadowJournalRoot();
  Require(!journal_root.empty(), "missing private journal directory");
  NoReparse(journal_root);
  manual_update::File lock(CreateMutexW(nullptr, TRUE, L"WeaselDeployerMutex"),
                           CloseHandle);
  Require(lock && GetLastError() != ERROR_ALREADY_EXISTS, "workspace busy");
  // Detect orphaned transactions before making any additional changes.
  fs::create_directories(journal_root);
  Require(PendingShadowTransactions(journal_root, profile).empty(),
          "unfinished public shadow transaction");
  // The confirmed plan is rechecked by ApplyShadowMigration immediately
  // before each write; no unrecognized overrides can be added to the plan.
  weasel::Client client;
  if (!client.Connect() || !client.StartMaintenance(true))
    return false;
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
    const bool ok =
        bool(api->deploy()) &&
        bool(api->deploy_config_file("weasel.yaml", "config_version"));
    api->finalize();
    return ok;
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
  return success;
}
}  // namespace weasel::dictionary_update
