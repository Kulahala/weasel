#include "../WeaselDeployer/WeaselDictionaryUpdate.h"
#include <iostream>

using namespace weasel::dictionary_update;

std::string Listing(const Digests& shas, size_t count = kNames.size()) {
  std::string json = R"([{"name":"ignored.md","sha":"unrelated"})";
  for (size_t i = 0; i < count; ++i) {
    const std::string name(kNames[i % kNames.size()]);
    json += R"(,{"type":"file","name":")" + name + R"(","path":"cn_dicts/)" +
            name + R"(","sha":")" + shas[i % kNames.size()] + R"("})";
  }
  return json + "]";
}

int wmain(int argc, wchar_t** argv) {
  if (argc == 2) {
    const auto result = Check(argv[1]);
    std::cout << "Live upstream dictionary comparison: "
              << (result == State::kAvailable ? "changed"
                  : result == State::kLatest  ? "same"
                                              : "error")
              << std::endl;
    return result == State::kError ? 1 : 0;
  }
  Digests baseline;
  std::ostringstream manifest;
  for (size_t i = 0; i < baseline.size(); ++i) {
    baseline[i] = std::string(40, static_cast<char>('a' + i));
    manifest << kNames[i] << ' ' << baseline[i] << '\n';
  }
  std::istringstream good(manifest.str());
  std::istringstream bad(manifest.str() + "unexpected");
  try {
    ReadBaseline(bad);
    return 2;
  } catch (...) {
  }
  if (ReadBaseline(good) != baseline ||
      Compare(baseline, Listing(baseline)) != State::kLatest ||
      Compare(baseline, Listing(baseline, 4)) != State::kError ||
      Compare(baseline, Listing(baseline, 6)) != State::kError ||
      Compare(baseline, R"({"message":"API rate limit exceeded"})") !=
          State::kError ||
      Compare(baseline, "not JSON") != State::kError)
    return 3;
  auto changed = baseline;
  changed[2] = std::string(40, '0');
  if (Compare(baseline, Listing(changed)) != State::kAvailable)
    return 4;
  changed[2] = "bad-sha";
  if (Compare(baseline, Listing(changed)) != State::kError)
    return 5;
  std::cout << "PASS real comparison policy: identical, changed, unrelated, "
               "missing, duplicate, malformed and rate-limited"
            << std::endl;
}
