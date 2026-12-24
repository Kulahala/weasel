#pragma once
#include "WeaselPublicDictionaryGeneration.h"
#include "WeaselPublicDictionaryManualFlow.h"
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

inline bool ActivatePublicDictionary(
    const public_dictionary::fs::path& installed,
    const public_dictionary::fs::path& profile,
    const public_dictionary::Digests& base,
    const public_dictionary::Snapshot& snapshot) {
  using namespace public_dictionary;
  wchar_t data[MAX_PATH]{};
  const auto size =
      ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", data, _countof(data));
  Require(size && size <= _countof(data) && fs::path(data).is_absolute(),
          "no local state directory");
  const auto state = fs::path(data) / L"Rime" / L"Weasel" / L"PublicDictionary";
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
            throw std::runtime_error(
                "maintenance unavailable; close running games or retry");
          }
          paused = true;
          // Another updater cannot be allowed to replace the baseline
          // between the user's consent and the maintenance boundary.
          const auto observed =
              fs::exists(pointer) ? ReadBounded(pointer, 40) : "";
          Require(previous == observed, "active generation changed");
          return deploy(shared, profile, compiled);
        });
    Require(published && WeaselRimeSharedDataPath() == state / snapshot.commit,
            "generation not activated");
    Require(resume(), "server did not acknowledge resuming");
  } catch (...) {
    if (published && ReadBounded(pointer, 40) == snapshot.commit) {
      if (previous.empty()) {
        Require(DeleteFileW(pointer.c_str()), "could not restore base pointer");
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
  return true;
}

inline int RunPublicDictionaryManual() {
  using namespace public_dictionary;
  bool checking = false;
  try {
    manual_update::File user_update(
        CreateMutexW(nullptr, TRUE, L"Local\\WeaselPublicIceManualV1"),
        CloseHandle);
    Require(user_update && GetLastError() != ERROR_ALREADY_EXISTS,
            "dictionary update already running");
    // Share the background metadata lock so automatic checks cannot overwrite
    // the manual result while the user is confirming or updating.
    manual_update::File check_lock(
        CreateMutexW(nullptr, TRUE, L"Local\\WeaselRimeIceCheckV1"),
        CloseHandle);
    Require(check_lock && GetLastError() != ERROR_ALREADY_EXISTS,
            "dictionary check already running; retry shortly");
    if (const auto recovered = RecoverPendingPublicShadows())
      return *recovered;
    const auto installed = WeaselSharedDataPath();
    const auto profile = WeaselUserDataPath();
    std::ifstream installed_input(installed / "rime-ice-public-tables.txt");
    const auto base = ReadBaseline(installed_input);
    checking = true;
    update_status::Publish(State::kChecking, update_status::kDictionaryValue);
    const auto snapshot = OfficialSnapshot();  // metadata only before consent
    const auto changes =
        PlanShadowMigration(installed, profile, base, kKnownLegacy);
    const auto matches_snapshot = [&] {
      std::ifstream active(WeaselRimeSharedDataPath() /
                           "rime-ice-public-tables.txt");
      return ReadBaseline(active) == snapshot.blobs;
    };
    const auto plan = PlanManualUpdate(
        !matches_snapshot(), !changes.empty(),
        std::any_of(changes.begin(), changes.end(),
                    [](const auto& change) { return change.was_stale; }));
    const bool zh = PRIMARYLANGID(get_language_id()) == LANG_CHINESE;
    const auto message = [&](const wchar_t* chinese, const wchar_t* english,
                             UINT flags = MB_OK | MB_ICONINFORMATION) {
      return MessageBoxW(nullptr, zh ? chinese : english,
                         zh ? L"\u96fe\u51c7\u516c\u5171\u8bcd\u5e93"
                            : L"Rime Ice public dictionaries",
                         flags);
    };
    checking = false;
    update_status::Publish(
        plan.NeedsUpdate() ? State::kAvailable : State::kLatest,
        update_status::kDictionaryValue);
    const auto result = ExecuteManualUpdate(
        plan,
        [&](ManualPlan selected) {
          return message(selected.migrate ? L"\u53d1\u73b0\u5df2\u8bc6\u522b"
                                            L"\u7684\u65e7\u516c\u5171"
                                            L"\u8bcd\u8868\u3002\u662f\u5426"
                                            L"\u8fc1\u79fb\u5e76\u66f4"
                                            L"\u65b0\u81f3\u5f53\u524d\u4e0a"
                                            L"\u6e38\u7248\u672c\uff1f"
                                            L"\u4e2a\u4eba\u8bcd\u5e93\u548c"
                                            L"\u8bbe\u7f6e\u4fdd\u7559\u3002"
                                          : L"\u53d1\u73b0\u96fe\u51c7\u516c"
                                            L"\u5171\u8bcd\u5e93\u66f4"
                                            L"\u65b0\u3002\u662f\u5426\u4e0b"
                                            L"\u8f7d\u5e76\u90e8\u7f72\uff1f"
                                            L"\u4e2a\u4eba\u8bcd\u5e93\u548c"
                                            L"\u8bbe\u7f6e\u4fdd\u7559\u3002",
                         selected.migrate
                             ? L"Retire verified old public overrides and "
                               L"update to the "
                               L"current upstream tables? Personal "
                               L"dictionaries and settings "
                               L"are preserved."
                             : L"Download and deploy current upstream Rime Ice "
                               L"public "
                               L"dictionaries? Personal dictionaries and "
                               L"settings are preserved.",
                         MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
        },
        [&] { return RunKnownShadowMigration(installed, profile, changes); },
        [&] {
          // Re-read after confirmed migration, not from stale pre-migration
          // state.
          VerifyEffectiveBaseline(installed, profile, base);
          if (matches_snapshot())
            return true;
          return ActivatePublicDictionary(installed, profile, base, snapshot);
        });
    if (result == ManualResult::kCancelled)
      return 0;
    if (result == ManualResult::kFailed) {
      message(
          L"\u8bcd\u5e93\u66f4\u65b0\u672a\u5b8c\u6210\uff0c\u8bf7\u9000"
          L"\u51fa\u6e38\u620f\u6216\u7a0d\u540e\u91cd\u8bd5\u3002",
          L"Dictionary update not completed. Close any running game or retry.",
          MB_OK | MB_ICONWARNING);
      return 1;
    }
    update_status::Publish(State::kLatest, update_status::kDictionaryValue);
    message(result == ManualResult::kLatest
                ? L"\u96fe\u51c7\u516c\u5171\u8bcd\u5e93\u5df2\u662f\u6700"
                  L"\u65b0\u7248\u3002"
                : L"\u96fe\u51c7\u516c\u5171\u8bcd\u5e93\u5df2\u66f4\u65b0"
                  L"\u5e76\u90e8\u7f72\u3002",
            result == ManualResult::kLatest
                ? L"Rime Ice public dictionaries are up to date."
                : L"Rime Ice public dictionaries updated and deployed.");
    return 0;
  } catch (const std::exception& e) {
    if (checking)
      update_status::Publish(State::kError, update_status::kDictionaryValue);
    MessageBoxW(nullptr, manual_update::WideAscii(e.what()).c_str(),
                L"Rime Ice public dictionary update not completed",
                MB_OK | MB_ICONWARNING);
    return 1;
  }
}
}  // namespace weasel::dictionary_update
