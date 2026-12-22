#pragma once
#include <WeaselLanguageBarUpdateStatus.h>
#include "WeaselManualUpdate.h"
#include "WeaselPublicDictionaryNames.h"
#include "WeaselPublicShadowMigration.h"
#include <array>
#include <fstream>

namespace weasel::dictionary_update {

inline constexpr wchar_t kUpstream[] =
    L"https://api.github.com/repos/iDvel/rime-ice/contents/cn_dicts?ref=main";
using public_dictionary::Digests;
using public_dictionary::IsBlobId;
using public_dictionary::kNames;
inline constexpr size_t kMetadataLimit = 65536;
using update_status::State;

inline Digests ReadBaseline(std::istream& input) {
  Digests result;
  for (size_t i = 0; i < result.size(); ++i) {
    std::string name;
    if (!(input >> name >> result[i]) || name != kNames[i] ||
        !IsBlobId(result[i]))
      manual_update::Fail();
  }
  std::string extra;
  if (input >> extra || !input.eof())
    manual_update::Fail();
  return result;
}

inline State Compare(const Digests& baseline, const std::string& json) {
  try {
    std::istringstream stream(json);
    boost::property_tree::ptree tree;
    boost::property_tree::read_json(stream, tree);
    Digests remote;
    for (const auto& row : tree) {
      if (!row.first.empty())
        return State::kError;
      const auto& item = row.second;
      const auto name = item.get<std::string>("name", "");
      const auto it = std::find(kNames.begin(), kNames.end(), name);
      if (it == kNames.end())
        continue;
      auto& sha = remote[it - kNames.begin()];
      const auto path = item.get<std::string>("path", "");
      if (!sha.empty() || item.get<std::string>("type", "") != "file" ||
          path != "cn_dicts/" + name)
        return State::kError;
      sha = item.get<std::string>("sha", "");
      if (!IsBlobId(sha))
        return State::kError;
    }
    for (const auto& sha : remote)
      if (sha.empty())
        return State::kError;
    return baseline == remote ? State::kLatest : State::kAvailable;
  } catch (...) {
    return State::kError;
  }
}

inline State Check(const std::filesystem::path& manifest) {
  try {
    // This reads only the installation's public manifest. No Rime profile,
    // personal dictionaries, or sync data are read or written.
    std::ifstream input(manifest);
    const auto baseline = ReadBaseline(input);
    const auto body = manual_update::Get(kUpstream, true, kMetadataLimit,
                                         [](size_t, size_t) {});
    return Compare(baseline, body);
  } catch (...) {
    return State::kError;
  }
}

inline int Run(const std::filesystem::path& profile) {
  using namespace update_status;
  const manual_update::File check_lock(
      CreateMutexW(nullptr, TRUE, L"Local\\WeaselRimeIceCheckV1"), CloseHandle);
  if (!check_lock || GetLastError() == ERROR_ALREADY_EXISTS)
    return check_lock ? 0 : 1;
  Publish(State::kChecking, kDictionaryValue);
  const auto installed = WeaselRimeSharedDataPath();
  auto result = Check(installed / L"rime-ice-public-tables.txt");
  // If bundled tables are current, a recognized older profile override can
  // still make the effective public vocabulary stale. Unknown-origin
  // profiles produce an error rather than advertising writable updates.
  if (result == State::kLatest) {
    try {
      std::ifstream manifest(installed / L"rime-ice-public-tables.txt");
      const auto changes = public_dictionary::PlanShadowMigration(
          installed, profile, ReadBaseline(manifest),
          public_dictionary::kKnownLegacy);
      if (std::any_of(changes.begin(), changes.end(),
                      [](const auto& item) { return item.was_stale; }))
        result = State::kAvailable;
    } catch (...) {
      result = State::kError;
    }
  }
  Publish(result, kDictionaryValue);
  return result == State::kError ? 1 : 0;
}

}  // namespace weasel::dictionary_update
