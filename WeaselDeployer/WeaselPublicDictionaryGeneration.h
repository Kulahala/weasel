#pragma once
#include "WeaselPublicDictionaryCore.h"

namespace weasel::public_dictionary {

inline bool IsManagedTable(const fs::path& relative) {
  if (relative.parent_path() != "cn_dicts")
    return false;
  const auto name = relative.filename().string();
  return std::find(kNames.begin(), kNames.end(), name) != kNames.end();
}

inline void CopyInstalledData(const fs::path& installed,
                              const fs::path& generation) {
  NoReparse(installed);
  NoReparse(generation);
  for (const auto& entry : fs::recursive_directory_iterator(installed)) {
    NoReparse(entry.path());
    const auto rel = entry.path().lexically_relative(installed);
    Require(!rel.empty() && rel.begin()->string() != "..",
            "unexpected installed asset path");
    if (rel == "rime-ice-public-tables.txt" || rel == "ready" ||
        rel == "base-release" || rel == "profile-id" ||
        rel == "base-fingerprint" || IsManagedTable(rel))
      continue;
    const auto destination = generation / rel;
    if (entry.is_directory())
      fs::create_directories(destination);
    else {
      Require(entry.is_regular_file(), "unsupported installed asset type");
      NoReparse(destination);
      Require(fs::copy_file(entry.path(), destination),
              "not a fresh generation");
    }
  }
}

// Release/config comparisons guard against using an old data snapshot after
// a program upgrade. The actual profile's Rime staging cache is separate
// from the prior generation, so failure cannot mutate that prior cache.
template <typename Fetch, typename Preflight, typename Deploy>
bool ActivateDownloadedGeneration(const fs::path& installed,
                                  const fs::path& profile,
                                  const fs::path& state,
                                  std::string_view release,
                                  const Digests& installed_baseline,
                                  const Snapshot& snapshot,
                                  Fetch fetch,
                                  Preflight preflight,
                                  Deploy deploy) {
  NoReparse(state);
  VerifyEffectiveBaseline(installed, profile, installed_baseline);
  Require(IsBlobId(snapshot.commit), "invalid upstream commit");
  const auto final_path = state / snapshot.commit;
  const auto scratch = state / ("draft-" + snapshot.commit + "-" +
                                std::to_string(GetCurrentProcessId()) + "-" +
                                std::to_string(GetTickCount64()));
  if (!fs::exists(final_path)) {
    Stage(scratch, snapshot, fetch, [&](const auto& stage) {
      CopyInstalledData(installed, stage);
      WriteExclusive(stage / "base-release", release);
      WriteExclusive(stage / "base-fingerprint",
                     InstalledFingerprint(installed));
      WriteExclusive(
          stage / "profile-id",
          GitBlobId(fs::absolute(profile).lexically_normal().u8string()));
      return preflight(stage);
    });
    fs::rename(scratch, final_path);
  }
  Require(
      ReadBounded(final_path / "ready", 40) == snapshot.commit &&
          ReadBounded(final_path / "base-release", 256) == release &&
          ReadBounded(final_path / "profile-id", 40) ==
              GitBlobId(fs::absolute(profile).lexically_normal().u8string()),
      "generation belongs to another base or profile");
  Require(ReadBounded(final_path / "base-fingerprint", 40) ==
              InstalledFingerprint(installed),
          "generation belongs to a different installed build");
  for (size_t i = 0; i < kNames.size(); ++i)
    VerifyTable(i,
                ReadBounded(final_path / "cn_dicts" / kNames[i], kTableLimit),
                snapshot);
  for (auto name : {"rime_ice.dict.yaml", "rime_ice.schema.yaml", "weasel.yaml",
                    "default.yaml"})
    Require(ReadBounded(final_path / name, 1024 * 1024) ==
                ReadBounded(installed / name, 1024 * 1024),
            "generation lost shared configuration");
  VerifyEffectiveBaseline(installed, profile, installed_baseline);
  const auto compiled = final_path / "profile-build";
  NoReparse(compiled);
  fs::create_directories(compiled);
  if (!deploy(final_path, compiled))
    return false;
  PublishReady(final_path, snapshot, state);
  return true;
}
}  // namespace weasel::public_dictionary
