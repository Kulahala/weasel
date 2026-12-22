#pragma once
#include "WeaselPublicDictionaryGeneration.h"
#include "WeaselPublicDictionaryUpstream.h"
#include "WeaselPublicShadowMigrationCommand.h"

namespace weasel::dictionary_update {

inline std::optional<int> RecoverPendingPublicShadows() {
  using namespace public_dictionary;
  const auto root = WeaselPublicShadowJournalRoot();
  if (root.empty())
    return std::nullopt;
  const auto profile = WeaselUserDataPath();
  const auto pending = PendingShadowTransactions(root, profile);
  if (pending.empty())
    return std::nullopt;
  Require(pending.size() == 1,
          "multiple pending dictionary transactions; inspect the private "
          "recovery folder");
  if (MessageBoxW(
          nullptr,
          L"\u68c0\u6d4b\u5230\u4e2d\u65ad\u7684\u516c\u5171\u8bcd\u5e93"
          L"\u66f4\u65b0\u3002\u662f\u5426\u4ece\u5907\u4efd\u6062"
          L"\u590d\u65e7\u8bcd\u5e93\u5e76\u91cd\u65b0\u90e8\u7f72\uff1f",
          L"Recover public dictionaries",
          MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
    return 1;

  manual_update::File exclusive(
      CreateMutexW(nullptr, TRUE, L"WeaselDeployerMutex"), CloseHandle);
  Require(exclusive && GetLastError() != ERROR_ALREADY_EXISTS,
          "workspace busy");
  weasel::Client client;
  if (!client.Connect() || !client.StartMaintenance(true))
    return 1;
  const auto resume = [&] {
    exclusive.reset();
    return client.Connect() && client.EndMaintenance();
  };
  try {
    RecoverShadowTransaction(profile, pending.front(), [&] {
      RIME_STRUCT(RimeTraits, traits);
      const auto shared = wtou8(WeaselSharedDataPath().wstring());
      const auto user = wtou8(profile.wstring());
      const auto distribution = wtou8(get_weasel_ime_name());
      traits.shared_data_dir = shared.c_str();
      traits.prebuilt_data_dir = shared.c_str();
      traits.user_data_dir = user.c_str();
      traits.distribution_name = distribution.c_str();
      traits.distribution_code_name = WEASEL_CODE_NAME;
      traits.distribution_version = WEASEL_PRODUCT_VERSION;
      traits.app_name = "rime.weasel";
      auto* api = rime_get_api();
      api->setup(&traits);
      api->deployer_initialize(nullptr);
      return bool(api->deploy()) &&
             bool(api->deploy_config_file("weasel.yaml", "config_version"));
    });
  } catch (...) {
    resume();  // pending journal keeps server safely suspended if recovery
               // failed.
    throw;
  }
  Require(resume(), "server did not acknowledge resuming");
  // A recovery is not an update. Never publish 'latest' for restored old data.
  update_status::Publish(State::kNotChecked, update_status::kDictionaryValue);
  return 0;
}

inline int RunPublicDictionaryManual() {
  using namespace public_dictionary;
  bool maintenance_rejected = false;
  try {
    manual_update::File user_update(
        CreateMutexW(nullptr, TRUE, L"Local\\WeaselPublicIceManualV1"),
        CloseHandle);
    Require(user_update && GetLastError() != ERROR_ALREADY_EXISTS,
            "dictionary update already running");
    if (const auto recovered = RecoverPendingPublicShadows())
      return *recovered;
    const auto current = WeaselRimeSharedDataPath();
    std::ifstream input(current / "rime-ice-public-tables.txt");
    const auto snapshot = OfficialSnapshot();  // metadata only before consent
    const auto installed = WeaselSharedDataPath();
    if (ReadBaseline(input) == snapshot.blobs) {
      if (current == installed)
        return RunKnownShadowMigration();
      update_status::Publish(State::kLatest, update_status::kDictionaryValue);
      return 0;
    }

    const auto profile = WeaselUserDataPath();
    std::ifstream installed_input(installed / "rime-ice-public-tables.txt");
    const auto base = ReadBaseline(installed_input);
    // Do not hide a profile shadow. Offer reversible retirement of proven
    // public copies first; unknown private changes cause a conflict.
    if (!PlanShadowMigration(installed, profile, base, kKnownLegacy).empty())
      return RunKnownShadowMigration(true);
    VerifyEffectiveBaseline(installed, profile, base);
    if (MessageBoxW(nullptr,
                    L"\u4e0b\u8f7d\u5e76\u66f4\u65b0\u96fe\u51c7\u4e0a\u6e38"
                    L"\u516c\u5171\u8bcd\u5e93\uff1f\u4e2a\u4eba\u8bcd\u5e93"
                    L"\u548c\u914d\u7f6e\u4e0d\u4f1a\u88ab\u66ff\u6362\u3002",
                    L"Rime Ice public dictionaries",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
      return 0;

    wchar_t data[MAX_PATH]{};
    const auto size =
        ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", data, _countof(data));
    Require(size && size <= _countof(data) && fs::path(data).is_absolute(),
            "no local state directory");
    const auto state =
        fs::path(data) / L"Rime" / L"Weasel" / L"PublicDictionary";
    NoReparse(state);
    fs::create_directories(state);
    const auto pointer = state / "active";
    const auto previous = fs::exists(pointer) ? ReadBounded(pointer, 40) : "";
    Require(previous.empty() || IsBlobId(previous), "invalid prior generation");

    manual_update::File lock(nullptr, CloseHandle);
    weasel::Client client;
    bool paused = false, published = false;
    const auto resume = [&] {
      lock.reset();
      if (!paused)
        return true;
      const bool ok = client.Connect() && client.EndMaintenance();
      if (ok)
        paused = false;
      return ok;
    };
    const auto deploy = [&](const fs::path& shared, const fs::path& user,
                            const fs::path& build) {
      RIME_STRUCT(RimeTraits, traits);
      const auto shared_name = wtou8(shared.wstring());
      const auto user_name = wtou8(user.wstring());
      const auto build_name = wtou8(build.wstring());
      const auto distribution = wtou8(get_weasel_ime_name());
      traits.shared_data_dir = shared_name.c_str();
      traits.prebuilt_data_dir = shared_name.c_str();
      traits.user_data_dir = user_name.c_str();
      traits.staging_dir = build_name.c_str();
      traits.distribution_name = distribution.c_str();
      traits.distribution_code_name = WEASEL_CODE_NAME;
      traits.distribution_version = WEASEL_PRODUCT_VERSION;
      traits.app_name = "rime.weasel";
      auto* api = rime_get_api();
      api->setup(&traits);
      api->deployer_initialize(nullptr);
      const bool ok = api->deploy() &&
                      api->deploy_config_file("weasel.yaml", "config_version");
      api->finalize();
      return ok && fs::is_regular_file(build / "rime_ice.table.bin");
    };
    try {
      published = ActivateDownloadedGeneration(
          installed, profile, state, WEASEL_PRODUCT_VERSION, base, snapshot,
          OfficialTable,
          [&](const auto& shared) {
            const auto dry =
                state / ("preflight-" + std::to_string(GetCurrentProcessId()) +
                         "-" + std::to_string(GetTickCount64()));
            Require(fs::create_directory(dry), "preflight directory exists");
            return deploy(shared, dry, dry / "build");
          },
          [&](const auto& shared, const auto& compiled) {
            lock.reset(CreateMutexW(nullptr, TRUE, L"WeaselDeployerMutex"));
            Require(lock && GetLastError() != ERROR_ALREADY_EXISTS,
                    "workspace busy");
            if (!client.Connect() || !client.StartMaintenance(true)) {
              maintenance_rejected = true;
              return false;
            }
            paused = true;
            // Another updater cannot be allowed to replace the baseline
            // between the user's consent and the maintenance boundary.
            const auto observed =
                fs::exists(pointer) ? ReadBounded(pointer, 40) : "";
            Require(previous == observed, "active generation changed");
            return deploy(shared, profile, compiled);
          });
      Require(
          published && WeaselRimeSharedDataPath() == state / snapshot.commit,
          "generation not activated");
      Require(resume(), "server did not acknowledge resuming");
    } catch (...) {
      if (published && ReadBounded(pointer, 40) == snapshot.commit) {
        if (previous.empty()) {
          Require(DeleteFileW(pointer.c_str()),
                  "could not restore base pointer");
        } else {
          const auto back =
              state / (L"rollback-" + std::to_wstring(GetCurrentProcessId()) +
                       L"-" + std::to_wstring(GetTickCount64()));
          WriteExclusive(back, previous);
          ReplaceFlushed(back, pointer);
        }
      }
      resume();
      throw;
    }
    update_status::Publish(State::kLatest, update_status::kDictionaryValue);
    return 0;  // Language bar reports result without grabbing focus again.
  } catch (const std::exception& e) {
    if (maintenance_rejected)
      return 1;
    MessageBoxW(nullptr, manual_update::WideAscii(e.what()).c_str(),
                L"Rime Ice public dictionary update not completed",
                MB_OK | MB_ICONWARNING);
    return 1;
  }
}
}  // namespace weasel::dictionary_update
