#include "../WeaselDeployer/WeaselManualUpdate.h"

using namespace weasel::manual_update;
int main(int argc, char**) {
  const std::string digest =
      "sha256:b3c33302a88a0806b0ab0ba3be9dc102e6026a44b7e6a05f171d4589b2d0784b";
  const std::string valid =
      "{\"draft\":false,\"prerelease\":false,\"tag_name\":\"v0.17.6\","
      "\"assets\":[{\"name\":\"weasel-0.17.6.0-installer.exe\",\"state\":"
      "\"uploaded\","
      "\"size\":5,\"digest\":\"" +
      digest +
      "\","
      "\"browser_download_url\":\"https://github.com/Kulahala/weasel/releases/"
      "download/"
      "v0.17.6/weasel-0.17.6.0-installer.exe\"}]}";
  const auto release = ReadRelease(valid, Version{0, 17, 4});
  if (!release || ReadRelease(valid, Version{0, 17, 6}) ||
      ReadRelease(valid, Version{0, 18, 0}) || ParseVersion("v0.17.6-beta") ||
      ParseVersion("v00.17.6") || ParseVersion("0.17.6.1") ||
      SafeGameExecutable(L"abc\\foo.exe") ||
      !SafeGameExecutable(L"Game Test.exe"))
    return 1;
  const auto rejects = [&](std::string from, std::string to) {
    auto corrupted = valid;
    const auto at = corrupted.find(from);
    if (at == std::string::npos)
      return false;
    corrupted.replace(at, from.size(), to);
    try {
      ReadRelease(corrupted, Version{0, 17, 4});
      return false;
    } catch (...) {
      return true;
    }
  };
  if (!rejects("https://github.com/", "http://github.com/") ||
      !rejects("github.com/Kulahala/", "github.com/other/") ||
      !rejects(digest, "sha256:invalid") ||
      !rejects("\"size\":5", "\"size\":200000000") ||
      !rejects("\"draft\":false", "\"draft\":true") ||
      !rejects("\"prerelease\":false", "\"prerelease\":true"))
    return 2;
  Asset file = *release;
  file.digest =
      "sha256:"
      "b3c33302a88a0806b0ab0ba3be9dc102e6026a7bb82e11d1811c873d8aa64219";
  if (!Matches(file, "MZabc") || Matches(file, "MZabd") ||
      Matches(file, std::string("MZabc\0x", 7)) || Matches(file, "AAabc"))
    return 3;
  if (argc > 1) {
    auto noop = [](size_t, size_t) {};
    auto json =
        Get(L"https://api.github.com/repos/Kulahala/weasel/releases/latest",
            true, 524288, noop);
    auto live = ReadRelease(json, Version{0, 17, 4});
    if (!live)
      return 4;
    auto bytes =
        Get(WideAscii(live->url), false, static_cast<size_t>(live->size), noop);
    if (!Matches(*live, bytes))
      return 5;
  }
  return 0;
}
