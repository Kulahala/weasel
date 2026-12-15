#pragma once
#include <WeaselLanguageBarUpdateStatus.h>
#include "WeaselManualUpdate.h"
#include <array>
#include <fstream>

namespace weasel::dictionary_update {

inline constexpr wchar_t kUpstream[] =
    L"https://api.github.com/repos/iDvel/rime-ice/contents/cn_dicts?ref=main";
inline constexpr std::array<std::string_view, 5> kNames{
    "8105.dict.yaml", "base.dict.yaml", "ext.dict.yaml", "tencent.dict.yaml",
    "others.dict.yaml"};
inline constexpr size_t kMetadataLimit = 65536;
using Digests = std::array<std::string, kNames.size()>;
using update_status::State;

inline bool IsBlobId(std::string_view sha) {
  return sha.size() == 40 && std::all_of(sha.begin(), sha.end(), [](char c) {
           return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
         });
}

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

inline int Run() {
  using namespace update_status;
  const manual_update::File check_lock(
      CreateMutexW(nullptr, TRUE, L"Local\\WeaselRimeIceCheckV1"), CloseHandle);
  if (!check_lock || GetLastError() == ERROR_ALREADY_EXISTS)
    return check_lock ? 0 : 1;
  Publish(State::kChecking, kDictionaryValue);
  wchar_t exe[MAX_PATH]{};
  const auto length = GetModuleFileNameW(nullptr, exe, _countof(exe));
  const State result = length && length < _countof(exe)
                           ? Check(std::filesystem::path(exe).parent_path() /
                                   L"data" / L"rime-ice-public-tables.txt")
                           : State::kError;
  Publish(result, kDictionaryValue);
  return result == State::kError ? 1 : 0;
}

}  // namespace weasel::dictionary_update
