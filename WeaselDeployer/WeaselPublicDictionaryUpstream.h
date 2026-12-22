#pragma once

#include "WeaselPublicDictionaryCore.h"
#include <boost/property_tree/json_parser.hpp>
#include <winhttp.h>

namespace weasel::public_dictionary {

inline std::string OfficialGet(const wchar_t* host,
                               const std::wstring& path,
                               size_t limit) {
  Require(limit && limit <= kTableLimit, "invalid download limit");
  const auto close = [](void* h) { WinHttpCloseHandle(h); };
  using Handle = std::unique_ptr<void, decltype(close)>;
  Handle session(WinHttpOpen(L"Kulahala-Weasel-Dictionaries/1.0",
                             WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0),
                 close);
  Require(session && WinHttpSetTimeouts(session.get(), 5000, 8000, 8000, 8000),
          "HTTP session failed");
  Handle connection(
      WinHttpConnect(session.get(), host, INTERNET_DEFAULT_HTTPS_PORT, 0),
      close);
  Require(bool(connection), "HTTP connection failed");
  Handle request(
      WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr,
                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                         WINHTTP_FLAG_SECURE),
      close);
  DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  Require(request &&
              WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY,
                               &policy, sizeof(policy)) &&
              WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS,
                                 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(request.get(), nullptr),
          "HTTPS GET failed");
  DWORD code{}, size = sizeof(code);
  Require(
      WinHttpQueryHeaders(request.get(),
                          WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &code, &size,
                          WINHTTP_NO_HEADER_INDEX) &&
          code == 200,
      "official HTTP request did not return 200");
  std::string result;
  std::array<char, 16384> buf{};
  const auto start = GetTickCount64();
  for (;;) {
    DWORD received{};
    Require(GetTickCount64() - start < 180000 &&
                WinHttpReadData(request.get(), buf.data(),
                                static_cast<DWORD>(buf.size()), &received) &&
                received <= limit - result.size(),
            "download timeout or size limit");
    if (!received)
      return result;
    result.append(buf.data(), received);
  }
}

inline boost::property_tree::ptree ParseDictionaryMetadata(
    const std::string& body) {
  std::istringstream stream(body);
  boost::property_tree::ptree tree;
  boost::property_tree::read_json(stream, tree);
  return tree;
}

inline Snapshot OfficialSnapshot() {
  const auto root = ParseDictionaryMetadata(OfficialGet(
      L"api.github.com", L"/repos/iDvel/rime-ice/git/ref/heads/main", 4096));
  Snapshot snapshot{};
  snapshot.commit = root.get<std::string>("object.sha");
  Require(root.get<std::string>("object.type") == "commit" &&
              IsBlobId(snapshot.commit),
          "invalid official Git ref");
  const auto rows = ParseDictionaryMetadata(OfficialGet(
      L"api.github.com",
      L"/repos/iDvel/rime-ice/contents/cn_dicts?ref=" +
          std::wstring(snapshot.commit.begin(), snapshot.commit.end()),
      65536));
  for (const auto& row : rows) {
    Require(row.first.empty(), "invalid official directory metadata");
    const auto name = row.second.get<std::string>("name", "");
    const auto entry = std::find(kNames.begin(), kNames.end(), name);
    if (entry == kNames.end())
      continue;
    const auto i = static_cast<size_t>(entry - kNames.begin());
    const auto size = row.second.get<uint64_t>("size");
    Require(snapshot.blobs[i].empty() &&
                row.second.get<std::string>("path") == "cn_dicts/" + name &&
                row.second.get<std::string>("type") == "file" && size > 0 &&
                size <= kTableLimit,
            "invalid official table metadata");
    snapshot.blobs[i] = row.second.get<std::string>("sha");
    snapshot.sizes[i] = static_cast<size_t>(size);
    Require(IsBlobId(snapshot.blobs[i]), "invalid official table blob");
  }
  for (const auto& blob : snapshot.blobs)
    Require(!blob.empty(), "missing allowlisted table");
  return snapshot;
}

inline std::string OfficialTable(std::string_view commit,
                                 std::string_view name,
                                 size_t limit) {
  Require(IsBlobId(commit) &&
              std::find(kNames.begin(), kNames.end(), name) != kNames.end(),
          "untrusted raw table request");
  return OfficialGet(L"raw.githubusercontent.com",
                     L"/iDvel/rime-ice/" +
                         std::wstring(commit.begin(), commit.end()) +
                         L"/cn_dicts/" + std::wstring(name.begin(), name.end()),
                     limit);
}
}  // namespace weasel::public_dictionary
