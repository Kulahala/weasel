#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace weasel::manual_update {

using Version = std::array<unsigned, 3>;
inline constexpr size_t kMaxInstallerBytes = 96u * 1024u * 1024u;
inline constexpr unsigned kDownloadUpdateMenuId = 40020;

inline std::optional<Version> ParseVersion(std::string_view text) {
  if (!text.empty() && text.front() == 'v')
    text.remove_prefix(1);
  Version out{};
  for (size_t i = 0; i < out.size(); ++i) {
    const size_t end = text.find('.');
    const auto part = text.substr(0, end);
    if (part.empty() || part.size() > 5 ||
        (part.size() > 1 && part.front() == '0') ||
        ((i + 1 != out.size()) != (end != std::string_view::npos)))
      return std::nullopt;
    for (const auto ch : part) {
      if (ch < '0' || ch > '9')
        return std::nullopt;
      out[i] = out[i] * 10 + (ch - '0');
    }
    if (out[i] > 65535)
      return std::nullopt;
    if (end != std::string_view::npos)
      text.remove_prefix(end + 1);
  }
  return out;
}

inline std::string InstallerName(std::string_view tag) {
  if (tag.empty() || tag.front() != 'v' || !ParseVersion(tag))
    return {};
  return "weasel-" + std::string(tag.substr(1)) + ".0-installer.exe";
}

inline bool IsDigest(std::string_view digest) {
  if (digest.substr(0, 7) != "sha256:" || digest.size() != 71)
    return false;
  for (char ch : digest.substr(7)) {
    if (!(ch >= '0' && ch <= '9') && !(ch >= 'a' && ch <= 'f'))
      return false;
  }
  return true;
}

inline bool ValidAsset(std::string_view tag,
                       std::string_view name,
                       std::string_view url,
                       std::string_view digest,
                       std::uint64_t bytes) {
  const auto expected = InstallerName(tag);
  return !expected.empty() && name == expected && bytes != 0 &&
         bytes <= kMaxInstallerBytes && IsDigest(digest) &&
         url == "https://github.com/Kulahala/weasel/releases/download/" +
                    std::string(tag) + "/" + expected;
}

inline bool SupportedDownloadHost(std::wstring_view host) {
  return host == L"github.com" ||
         host == L"release-assets.githubusercontent.com" ||
         host == L"objects.githubusercontent.com" ||
         host == L"github-releases.githubusercontent.com";
}

inline bool SafeGameExecutable(std::wstring_view name) {
  if (name.size() < 5 || name.size() > 128 ||
      name.substr(name.size() - 4) != L".exe")
    return false;
  for (const auto ch : name) {
    if (ch < 32 || ch == L'\\' || ch == L'/' || ch == L'"' || ch == L':' ||
        ch == L'*' || ch == L'?')
      return false;
  }
  return true;
}
}  // namespace weasel::manual_update
