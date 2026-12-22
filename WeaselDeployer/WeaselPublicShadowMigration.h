#pragma once
#include "WeaselPublicDictionaryCore.h"
#include <vector>

namespace weasel::public_dictionary {

// One explicitly validated historic official snapshot for v0.17.7-era
// profiles. Unknown origins always require a separate review. Never infer
// ownership from filenames, timestamps, or textual similarity.
inline const Digests kKnownLegacy{
    "", "459b42f03909402b5b6ae74e1cdc9b1c169fbae9",
    "8bfaa9d17cc14a19a3f6cc0e55d8fb158e1755e2",
    "cc0311a390480607a7bd804025aa5d1e5556e196", ""};

struct ShadowChange {
  size_t slot;
  std::string previous;
  bool was_stale;
};

inline std::vector<ShadowChange> PlanShadowMigration(const fs::path& installed,
                                                     const fs::path& profile,
                                                     const Digests& baseline,
                                                     const Digests& allowed) {
  std::vector<ShadowChange> changes;
  for (size_t i = 0; i < kNames.size(); ++i) {
    const auto rel = fs::path("cn_dicts") / kNames[i];
    const auto local = profile / rel;
    NoReparse(local);
    if (!fs::exists(local))
      continue;
    auto earlier = ReadBounded(local, kTableLimit);
    const bool was_stale = !MatchesCheckoutBlob(earlier, baseline[i]);
    Require(!was_stale || MatchesCheckoutBlob(earlier, allowed[i]),
            "unrecognized profile table; migration not permitted");
    auto current = ReadBounded(installed / rel, kTableLimit);
    Require(MatchesCheckoutBlob(current, baseline[i]) &&
                DictionaryType(kNames[i], current),
            "installed public table no longer matches baseline");
    changes.push_back({i, std::move(earlier), was_stale});
  }
  return changes;
}

inline fs::path ShadowTarget(const fs::path& profile, size_t slot) {
  return profile / "cn_dicts" / kNames.at(slot);
}

inline void ReplaceFlushed(const fs::path& staged, const fs::path& active) {
  NoReparse(staged);
  NoReparse(active);
  // No COPY_ALLOWED: a cross-volume move is never presented as atomic.
  Require(MoveFileExW(staged.c_str(), active.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
          "atomic table replacement failed");
}

// Fresh absolute journal path from a private non-sync state directory.
// Caller holds exclusive profile maintenance lock and has accepted the plan.
template <typename Deploy>
bool ApplyShadowMigration(const fs::path& profile,
                          const fs::path& journal,
                          const std::vector<ShadowChange>& changes,
                          Deploy deploy) {
  Require(!changes.empty(), "nothing to migrate");
  NoReparse(journal);
  Require(fs::create_directory(journal), "journal exists");
  std::string pending;
  std::array<bool, kNames.size()> planned{};
  for (const auto& change : changes) {
    const auto slot = change.slot;
    const auto name = std::string(kNames.at(slot));
    Require(!planned[slot], "duplicate migration table");
    planned[slot] = true;
    Require(ReadBounded(ShadowTarget(profile, slot), kTableLimit) ==
                change.previous,
            "profile changed after confirmation");
    WriteExclusive(journal / (name + ".previous"), change.previous);
    pending += name + " " + GitBlobId(change.previous) + " -\n";
  }
  WriteExclusive(
      journal / "profile-id",
      GitBlobId(fs::absolute(profile).lexically_normal().u8string()));
  WriteExclusive(journal / "pending", pending);
  size_t changed = 0;
  try {
    for (const auto& change : changes) {
      const auto target = ShadowTarget(profile, change.slot);
      Require(ReadBounded(target, kTableLimit) == change.previous,
              "profile changed immediately before replace");
      const auto retired =
          journal / (std::string(kNames[change.slot]) + ".retired");
      NoReparse(retired);
      Require(
          MoveFileExW(target.c_str(), retired.c_str(), MOVEFILE_WRITE_THROUGH),
          "could not retire public override; state and profile must be on the "
          "same volume");
      ++changed;
    }
    Require(deploy(), "deployment failed");
    WriteExclusive(journal / "deployed", "ok\n");
    return true;
  } catch (...) {
    while (changed) {
      const auto& change = changes[--changed];
      const auto target = ShadowTarget(profile, change.slot);
      Require(!fs::exists(target),
              "rollback conflict; earlier bytes kept in journal");
      const auto restore =
          journal / (std::string(kNames[change.slot]) + ".restore");
      WriteExclusive(restore, change.previous);
      ReplaceFlushed(restore, target);
    }
    Require(deploy(), "old source restored; rollback deployment failed");
    WriteExclusive(journal / "rolled-back", "ok\n");
    return false;
  }
}

inline std::string ShadowProfileIdentity(const fs::path& profile) {
  return GitBlobId(fs::absolute(profile).lexically_normal().u8string());
}

inline std::vector<fs::path> PendingShadowTransactions(
    const fs::path& root,
    const fs::path& profile) {
  NoReparse(root);
  std::vector<fs::path> result;
  if (!fs::exists(root))
    return result;
  const auto identity = ShadowProfileIdentity(profile);
  for (const auto& entry : fs::directory_iterator(root)) {
    const auto p = entry.path();
    NoReparse(p);
    if (!entry.is_directory() || !fs::exists(p / "pending") ||
        fs::exists(p / "deployed") || fs::exists(p / "rolled-back"))
      continue;
    Require(fs::exists(p / "profile-id"), "unbound pending shadow journal");
    if (ReadBounded(p / "profile-id", 40) == identity)
      result.push_back(p);
  }
  return result;
}

template <typename Deploy>
void RecoverShadowTransaction(const fs::path& profile,
                              const fs::path& journal,
                              Deploy deploy) {
  Require(ReadBounded(journal / "profile-id", 40) ==
                  ShadowProfileIdentity(profile) &&
              !fs::exists(journal / "deployed") &&
              !fs::exists(journal / "rolled-back"),
          "unrelated or completed shadow journal");
  std::istringstream entries(ReadBounded(journal / "pending", 4096));
  std::vector<std::pair<fs::path, std::string>> missing;
  std::array<bool, kNames.size()> observed{};
  for (std::string name, id, operation; entries >> name;) {
    Require(
        bool(entries >> id >> operation) && operation == "-" && IsBlobId(id),
        "invalid journal entry");
    const auto found = std::find(kNames.begin(), kNames.end(), name);
    Require(found != kNames.end(), "journal contains non-public table");
    const auto i = static_cast<size_t>(found - kNames.begin());
    Require(!observed[i], "duplicate journal entry");
    observed[i] = true;
    const auto active = ShadowTarget(profile, i);
    auto prior = ReadBounded(journal / (name + ".previous"), kTableLimit);
    Require(GitBlobId(prior) == id, "journal backup data mismatch");
    NoReparse(active);
    if (fs::exists(active))
      Require(ReadBounded(active, kTableLimit) == prior,
              "profile has changed since interruption");
    else
      missing.emplace_back(active, std::move(prior));
  }
  Require(
      std::any_of(observed.begin(), observed.end(), [](bool v) { return v; }),
      "empty pending journal");
  for (size_t i = 0; i < missing.size(); ++i) {
    const auto temporary = journal / ("recover-" + std::to_string(i) + "-" +
                                      std::to_string(GetTickCount64()));
    WriteExclusive(temporary, missing[i].second);
    // Never replace a new user file during recovery.
    Require(MoveFileExW(temporary.c_str(), missing[i].first.c_str(),
                        MOVEFILE_WRITE_THROUGH),
            "could not restore a retired table");
  }
  Require(deploy(), "earlier source restored but deployment did not complete");
  WriteExclusive(journal / "rolled-back", "recovered\n");
}

}  // namespace weasel::public_dictionary
