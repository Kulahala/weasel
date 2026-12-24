#include "WeaselPublicDictionaryCore.h"
#include "WeaselPublicDictionaryGeneration.h"
#include "WeaselPublicDictionaryManualFlow.h"
#include "WeaselPublicShadowMigration.h"
#include <iostream>
#include <vector>
using namespace weasel::public_dictionary;

template <class F>
void Reject(F f) {
  bool rejected = false;
  try {
    f();
  } catch (const std::runtime_error&) {
    rejected = true;
  }
  Require(rejected, "expected rejection");
}

int main(int argc, char** argv) {
  try {
    Require(argc == 2 || argc == 3,
            "usage: dict-core-test state [remote-fixture]");
    const auto flow = [](ManualPlan plan, bool consent, bool migrated,
                         bool activated, ManualResult expected,
                         const std::string& expected_calls) {
      std::string calls;
      const auto result = ExecuteManualUpdate(
          plan,
          [&](ManualPlan actual) {
            calls += 'C';
            Require(actual.migrate == plan.migrate &&
                        actual.download == plan.download,
                    "wrong confirmation");
            return consent;
          },
          [&] {
            calls += 'M';
            return migrated;
          },
          [&] {
            calls += 'A';
            return activated;
          });
      Require(result == expected && calls == expected_calls,
              "manual dictionary flow order/result mismatch");
    };
    flow(PlanManualUpdate(false, false, false), true, true, true,
         ManualResult::kLatest, "");
    flow(PlanManualUpdate(false, true, false), true, true, true,
         ManualResult::kLatest, "");
    flow(PlanManualUpdate(true, false, false), true, true, true,
         ManualResult::kUpdated, "CA");
    flow(PlanManualUpdate(false, true, true), true, true, true,
         ManualResult::kUpdated, "CMA");
    flow(PlanManualUpdate(true, true, false), true, true, true,
         ManualResult::kUpdated, "CMA");
    flow(PlanManualUpdate(true, true, true), false, true, true,
         ManualResult::kCancelled, "C");
    flow(PlanManualUpdate(true, true, true), true, false, true,
         ManualResult::kFailed, "CM");
    flow(PlanManualUpdate(true, true, true), true, true, false,
         ManualResult::kFailed, "CMA");
    std::cout << "PASS unified manual flow: 8 cases" << std::endl;
    const fs::path state = argv[1];
    Require(fs::create_directory(state), "fresh state required");
    WriteExclusive(state / "active", std::string(40, '1'));
    Snapshot remote{std::string(40, 'a')};
    std::array<std::string, 5> body;
    for (size_t i = 0; i < kNames.size(); ++i) {
      body[i] = "---\nname: " +
                std::string(kNames[i].substr(0, kNames[i].find('.'))) +
                "\nversion: \"2026-12-22\"\n...\n测试\tceshi\t1\n";
      remote.blobs[i] = GitBlobId(body[i]);
      remote.sizes[i] = body[i].size();
    }
    std::string windows;
    for (char c : body[0]) {
      if (c == '\n')
        windows += '\r';
      windows += c;
    }
    Require(MatchesCheckoutBlob(windows, remote.blobs[0]),
            "CRLF checkout not recognized");
    windows[0] = 'X';
    Require(!MatchesCheckoutBlob(windows, remote.blobs[0]),
            "local content change accepted");
    auto fetch = [&](std::string commit, std::string_view name, size_t limit) {
      Require(commit == remote.commit, "unpinned fetch");
      const auto i = static_cast<size_t>(
          std::find(kNames.begin(), kNames.end(), name) - kNames.begin());
      Require(i < body.size() && limit == body[i].size(), "unexpected fetch");
      return body[i];
    };
    auto keep = [&] {
      Require(ReadBounded(state / "active", 40) == std::string(40, '1'),
              "previous active lost");
    };
    Reject([&] {
      Stage(
          state / "corrupt", remote,
          [&](auto c, auto n, auto l) {
            auto s = fetch(c, n, l);
            s.back() = 'x';
            return s;
          },
          [](const auto&) { return true; });
    });
    keep();
    Reject([&] {
      Stage(state / "bad-preflight", remote, fetch,
            [](const auto&) { return false; });
    });
    keep();
    Reject([&] { PublishReady(state / remote.commit, remote, state); });
    keep();
    Stage(state / remote.commit, remote, fetch,
          [](const auto&) { return true; });
    VerifyEffectiveBaseline(state / remote.commit, state / "fresh-profile",
                            remote.blobs);
    fs::create_directories(state / "profile" / "cn_dicts");
    WriteExclusive(state / "profile" / "cn_dicts" / kNames[0], "user-local");
    Reject([&] {
      VerifyEffectiveBaseline(state / remote.commit, state / "profile",
                              remote.blobs);
    });
    keep();
    HANDLE lock =
        CreateFileW((state / "active").c_str(), GENERIC_READ, FILE_SHARE_READ,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(lock != INVALID_HANDLE_VALUE, "test lock failed");
    Reject([&] { PublishReady(state / remote.commit, remote, state); });
    keep();
    CloseHandle(lock);
    Sleep(20);  // distinguish publication attempt temp names for this test
    PublishReady(state / remote.commit, remote, state);
    Require(ReadBounded(state / "active", 40) == remote.commit,
            "not published");
    Require(ReadBounded(state / "profile" / "cn_dicts" / kNames[0], 100) ==
                "user-local",
            "profile changed");
    auto base = state / "install-base";
    fs::copy(state / remote.commit, base, fs::copy_options::recursive);
    const auto profile = state / "fresh-profile";
    Require(ResolveGeneration(base, profile, state, "fixture") == base,
            "unbound base accepted");
    WriteExclusive(state / remote.commit / "base-release", "fixture");
    WriteExclusive(
        state / remote.commit / "profile-id",
        GitBlobId(fs::absolute(profile).lexically_normal().u8string()));
    for (auto name : {"rime_ice.dict.yaml", "rime_ice.schema.yaml",
                      "weasel.yaml", "default.yaml"}) {
      WriteExclusive(base / name, "fixture-key: preserved\n");
      WriteExclusive(state / remote.commit / name, "fixture-key: preserved\n");
    }
    WriteExclusive(state / remote.commit / "base-fingerprint",
                   InstalledFingerprint(base));
    Require(ResolveGeneration(base, profile, state, "fixture") ==
                state / remote.commit,
            "ready generation not resolved");
    Require(ResolveGeneration(base, profile, state, "next-release") == base,
            "old base survived program upgrade");
    Require(
        ResolveGeneration(base, state / "profile", state, "fixture") == base,
        "shadow bypassed resolver");
    const auto shadow = state / "known-profile";
    fs::create_directories(shadow / "cn_dicts");
    const auto first = ShadowTarget(shadow, 0);
    const auto earlier = body[0] + "historical\tlishi\t1\n";
    WriteExclusive(first, earlier);
    WriteExclusive(ShadowTarget(shadow, 1), body[1]);
    WriteExclusive(shadow / "cn_dicts" / "shouxin.dict.yaml",
                   "private-sentinel");
    Digests trusted{};
    trusted[0] = GitBlobId(earlier);
    Reject([&] { PlanShadowMigration(base, shadow, remote.blobs, Digests{}); });
    auto migration = PlanShadowMigration(base, shadow, remote.blobs, trusted);
    Require(migration.size() == 2, "unexpected migrations");
    size_t calls = 0;
    Require(migration[0].was_stale && !migration[1].was_stale,
            "current official shadow classification");
    Require(!ApplyShadowMigration(shadow, state / "rollback", migration,
                                  [&] { return ++calls == 2; }),
            "failed deploy unexpectedly committed");
    Require(ReadBounded(first, kTableLimit) == earlier,
            "failed deploy did not restore shadow");
    Require(ApplyShadowMigration(shadow, state / "migration", migration,
                                 [] { return true; }),
            "positive migration failed");
    Require(!fs::exists(first) && !fs::exists(ShadowTarget(shadow, 1)),
            "known shadow not updated");
    Require(ReadBounded(shadow / "cn_dicts" / "shouxin.dict.yaml", 100) ==
                "private-sentinel",
            "personal table modified");
    WriteExclusive(base / "same-version-new-model.dat",
                   "different installed asset");
    Require(ResolveGeneration(base, profile, state, "fixture") == base,
            "same-version installer replacement not detected");
    auto staged_state = state / "fresh-state";
    fs::create_directory(staged_state);
    WriteExclusive(base / "model-resource.dat", "keep me");
    Require(!ActivateDownloadedGeneration(
                base, profile, staged_state, "fixture", remote.blobs, remote,
                fetch, [](const auto&) { return true; },
                [](const auto&, const auto&) { return false; }),
            "failed deploy accepted");
    Require(!fs::exists(staged_state / "active"),
            "failed deploy changed active pointer");
    Require(ActivateDownloadedGeneration(
                base, profile, staged_state, "fixture", remote.blobs, remote,
                fetch, [](const auto&) { return true; },
                [](const auto& data, const auto&) {
                  return ReadBounded(data / "model-resource.dat", 100) ==
                         "keep me";
                }),
            "verified generation not activated");
    Require(ResolveGeneration(base, profile, staged_state, "fixture") ==
                staged_state / remote.commit,
            "candidate not visible after publish");
    // Exercise the unified entry with the real shadow and generation
    // transactions, not just callback counters. Use a newer public snapshot and
    // synthetic data.
    const auto combined = state / "combined-profile";
    fs::create_directories(combined / "cn_dicts");
    WriteExclusive(ShadowTarget(combined, 0), earlier);
    WriteExclusive(combined / "cn_dicts" / "shouxin.dict.yaml",
                   "private-sentinel");
    const auto combined_state = state / "combined-state";
    fs::create_directory(combined_state);
    Snapshot newer = remote;
    newer.commit = std::string(40, 'b');
    auto newer_body = body;
    newer_body[2] += "fresh\tfresh\t10\n";
    newer.blobs[2] = GitBlobId(newer_body[2]);
    newer.sizes[2] = newer_body[2].size();
    const auto combined_changes =
        PlanShadowMigration(base, combined, remote.blobs, trusted);
    int confirmations = 0;
    int downloads = 0;
    const auto migrate_combined = [&] {
      return ApplyShadowMigration(combined, state / "combined-journal",
                                  combined_changes, [] { return true; });
    };
    const auto activate_combined = [&] {
      return ActivateDownloadedGeneration(
          base, combined, combined_state, "fixture", remote.blobs, newer,
          [&](std::string_view commit, std::string_view name, size_t size) {
            ++downloads;
            Require(commit == newer.commit, "unpinned combined download");
            const auto i =
                std::find(kNames.begin(), kNames.end(), name) - kNames.begin();
            Require(i < kNames.size() && size == newer_body[i].size(),
                    "unexpected table");
            return newer_body[i];
          },
          [](const auto&) { return true; },
          [](const auto&, const auto&) { return true; });
    };
    const auto combined_plan = PlanManualUpdate(true, true, true);
    Require(
        ExecuteManualUpdate(
            combined_plan,
            [&](ManualPlan) {
              ++confirmations;
              return false;
            },
            migrate_combined, activate_combined) == ManualResult::kCancelled,
        "combined cancellation failed");
    Require(confirmations == 1 && downloads == 0 &&
                fs::exists(ShadowTarget(combined, 0)) &&
                !fs::exists(combined_state / "active"),
            "cancel mutated profile or downloaded");
    confirmations = 0;
    Require(ExecuteManualUpdate(
                combined_plan,
                [&](ManualPlan) {
                  ++confirmations;
                  return true;
                },
                migrate_combined, activate_combined) == ManualResult::kUpdated,
            "combined migration and update failed");
    Require(confirmations == 1 && downloads == kNames.size() &&
                !fs::exists(ShadowTarget(combined, 0)) &&
                ReadBounded(combined / "cn_dicts" / "shouxin.dict.yaml", 100) ==
                    "private-sentinel" &&
                ResolveGeneration(base, combined, combined_state, "fixture") ==
                    combined_state / newer.commit,
            "combined action failed to preserve and activate data");
    std::cout << "PASS single-confirmation real transaction and cancellation"
              << std::endl;
    const auto interrupted = state / "interrupted";
    fs::create_directory(interrupted);
    WriteExclusive(interrupted / "profile-id", ShadowProfileIdentity(shadow));
    WriteExclusive(interrupted / "8105.dict.yaml.previous", earlier);
    WriteExclusive(interrupted / "pending", std::string("8105.dict.yaml ") +
                                                GitBlobId(earlier) + " -\n");
    Require(PendingShadowTransactions(state, shadow).size() == 1,
            "interruption not detected");
    Reject([&] {
      RecoverShadowTransaction(profile, interrupted, [] { return true; });
    });
    RecoverShadowTransaction(shadow, interrupted, [] { return true; });
    Require(PendingShadowTransactions(state, shadow).empty() &&
                ReadBounded(first, kTableLimit) == earlier,
            "interrupted retirement not recovered");
    if (argc == 3) {
      const fs::path fixture = argv[2];
      auto metadata =
          std::istringstream(ReadBounded(fixture / "snapshot", 4096));
      Snapshot real;
      Require(bool(metadata >> real.commit), "missing commit");
      for (size_t i = 0; i < kNames.size(); ++i) {
        std::string name;
        Require(bool(metadata >> name >> real.blobs[i] >> real.sizes[i]) &&
                    name == kNames[i],
                "bad metadata");
        VerifyTable(i, ReadBounded(fixture / name, kTableLimit), real);
      }
      std::cout << "Verified five real pinned upstream dictionaries: "
                << real.commit << "\n";
    }
    std::cout << "PASS staged hashes; corrupt data; rejected deployment; "
                 "shadow protection; atomic pointer publish\n";
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
