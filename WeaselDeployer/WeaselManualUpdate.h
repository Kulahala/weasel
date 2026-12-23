#pragma once

#include <WeaselConstants.h>
#include <WeaselGameUpdateDeferral.h>
#include <WeaselManualUpdatePolicy.h>
#include <WeaselUpdateToastIdentity.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>
#include <boost/property_tree/json_parser.hpp>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace weasel::manual_update {

namespace fs = std::filesystem;
using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using File = std::unique_ptr<void, decltype(&CloseHandle)>;
struct Cancelled {};
struct GameRunning {};

[[noreturn]] inline void Fail() {
  throw std::runtime_error("Invalid or unavailable release");
}

struct Asset {
  std::string tag;
  std::string name;
  std::string url;
  std::string digest;
  std::uint64_t size;
};

inline std::optional<Asset> ReadRelease(const std::string& json,
                                        const Version& current) {
  std::istringstream input(json);
  boost::property_tree::ptree tree;
  boost::property_tree::read_json(input, tree);
  if (tree.get<bool>("draft", true) || tree.get<bool>("prerelease", true))
    Fail();
  const auto tag = tree.get<std::string>("tag_name", "");
  const auto version = ParseVersion(tag);
  if (!version || InstallerName(tag).empty())
    Fail();
  if (*version <= current)
    return std::nullopt;
  const auto expected = InstallerName(tag);
  std::optional<Asset> result;
  for (const auto& row : tree.get_child("assets")) {
    const auto& item = row.second;
    const auto name = item.get<std::string>("name", "");
    if (name != expected)
      continue;
    Asset asset{tag, name, item.get<std::string>("browser_download_url", ""),
                item.get<std::string>("digest", ""),
                item.get<std::uint64_t>("size", 0)};
    if (result || item.get<std::string>("state", "") != "uploaded" ||
        !ValidAsset(asset.tag, asset.name, asset.url, asset.digest, asset.size))
      Fail();
    result = std::move(asset);
  }
  if (!result)
    Fail();
  return result;
}

inline std::wstring WideAscii(std::string_view src) {
  return {src.begin(), src.end()};
}

inline std::wstring Redirect(HINTERNET request) {
  DWORD size = 0;
  WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION,
                      WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size,
                      WINHTTP_NO_HEADER_INDEX);
  if (!size || size > 32768)
    Fail();
  std::wstring location(size / sizeof(wchar_t), L'\0');
  if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION,
                           WINHTTP_HEADER_NAME_BY_INDEX, location.data(), &size,
                           WINHTTP_NO_HEADER_INDEX))
    Fail();
  location.resize(wcslen(location.c_str()));
  return location;
}

template <class Tick>
inline std::string Get(std::wstring url, bool api, size_t limit, Tick tick) {
  Internet session(
      WinHttpOpen(L"Kulahala-Weasel-Updater/1.0",
                  WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                  WINHTTP_NO_PROXY_BYPASS, 0),
      WinHttpCloseHandle);
  if (!session || !WinHttpSetTimeouts(session.get(), 5000, 8000, 8000, 8000))
    Fail();
  const auto started = GetTickCount64();
  for (int hop = 0; hop < 5; ++hop) {
    tick(0, limit);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength =
        parts.dwUserNameLength = parts.dwPasswordLength = 1;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) ||
        parts.nScheme != INTERNET_SCHEME_HTTPS ||
        parts.nPort != INTERNET_DEFAULT_HTTPS_PORT || parts.dwUserNameLength ||
        parts.dwPasswordLength)
      Fail();
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    if (api ? (host != L"api.github.com" || hop != 0)
            : !SupportedDownloadHost(host))
      Fail();
    std::wstring object(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength)
      object.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    Internet connection(
        WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0),
        WinHttpCloseHandle);
    if (!connection)
      Fail();
    Internet request(
        WinHttpOpenRequest(connection.get(), L"GET", object.c_str(), nullptr,
                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                           WINHTTP_FLAG_SECURE),
        WinHttpCloseHandle);
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!request ||
        !WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY,
                          &policy, sizeof(policy)) ||
        !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr))
      Fail();
    DWORD code = 0, size = sizeof(code);
    if (!WinHttpQueryHeaders(
            request.get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &code, &size,
            WINHTTP_NO_HEADER_INDEX))
      Fail();
    if (!api && (code == 301 || code == 302 || code == 303 || code == 307 ||
                 code == 308)) {
      url = Redirect(request.get());
      continue;
    }
    if (code != 200)
      Fail();
    std::string content;
    std::array<char, 16384> buf{};
    for (;;) {
      DWORD read = 0;
      if (GetTickCount64() - started > 180000 ||
          !WinHttpReadData(request.get(), buf.data(),
                           static_cast<DWORD>(buf.size()), &read) ||
          read > limit - content.size())
        Fail();
      if (!read)
        return content;
      content.append(buf.data(), read);
      tick(content.size(), limit);
    }
  }
  Fail();
}

inline bool Matches(const Asset& asset, const std::string& bytes) {
  if (bytes.size() != asset.size || bytes.size() > kMaxInstallerBytes ||
      !IsDigest(asset.digest) || bytes.size() < 2 || bytes[0] != 'M' ||
      bytes[1] != 'Z')
    return false;
  BCRYPT_ALG_HANDLE raw = nullptr;
  if (BCryptOpenAlgorithmProvider(&raw, BCRYPT_SHA256_ALGORITHM, nullptr, 0) <
      0)
    return false;
  const auto close = [](void* h) { BCryptCloseAlgorithmProvider(h, 0); };
  std::unique_ptr<void, decltype(close)> handle(raw, close);
  ULONG object_size = 0, received = 0;
  if (BCryptGetProperty(raw, BCRYPT_OBJECT_LENGTH,
                        reinterpret_cast<PUCHAR>(&object_size),
                        sizeof(object_size), &received, 0) < 0 ||
      received != sizeof(object_size) || object_size == 0)
    return false;
  std::vector<UCHAR> object(object_size);
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptCreateHash(raw, &hash, object.data(), object_size, nullptr, 0, 0) <
      0)
    return false;
  const auto destroy = [](void* h) { BCryptDestroyHash(h); };
  std::unique_ptr<void, decltype(destroy)> hash_handle(hash, destroy);
  std::array<UCHAR, 32> digest{};
  if (BCryptHashData(hash,
                     reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                     static_cast<ULONG>(bytes.size()), 0) < 0 ||
      BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()),
                       0) < 0)
    return false;
  constexpr char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < digest.size(); ++i) {
    if (asset.digest[7 + 2 * i] != hex[digest[i] >> 4] ||
        asset.digest[8 + 2 * i] != hex[digest[i] & 15])
      return false;
  }
  return true;
}

inline File WriteNew(const fs::path& path, std::string_view bytes) {
  const auto raw = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (raw == INVALID_HANDLE_VALUE)
    Fail();
  File handle(raw, CloseHandle);
  DWORD wrote = 0;
  if (!WriteFile(raw, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote,
                 nullptr) ||
      wrote != bytes.size() || !FlushFileBuffers(raw))
    Fail();
  return handle;
}

struct StagedInstaller {
  fs::path dir;
  fs::path file;
  // After ShellExecute succeeds, the installer owns the staged executable.
  // Keep it in the system temp directory: deleting it while setup is opening
  // or holding it can race the installer, and waiting here locks this EXE.
  void ReleaseToInstaller() {
    file.clear();
    dir.clear();
  }
  ~StagedInstaller() {
    if (!file.empty())
      DeleteFileW(file.c_str());
    if (!dir.empty())
      RemoveDirectoryW(dir.c_str());
  }
};

inline void Stage(StagedInstaller& stage,
                  const Asset& asset,
                  const std::string& bytes) {
  std::array<wchar_t, MAX_PATH + 2> temp{};
  const DWORD length =
      GetTempPathW(static_cast<DWORD>(temp.size()), temp.data());
  GUID id{};
  wchar_t guid[40]{};
  if (!length || length >= temp.size() || FAILED(CoCreateGuid(&id)) ||
      !StringFromGUID2(id, guid, static_cast<int>(std::size(guid))))
    Fail();
  const auto directory =
      fs::path(temp.data()) / (std::wstring(L"Weasel-Update-") + guid);
  if (!CreateDirectoryW(directory.c_str(), nullptr))
    Fail();
  stage.dir = directory;
  stage.file = directory / WideAscii(asset.name);
  WriteNew(stage.file, bytes);
  WriteNew(stage.file.wstring() + L":Zone.Identifier",
           "[ZoneTransfer]\r\nZoneId=3\r\n");
}

inline int Run(int argc, wchar_t* argv[]) {
  std::vector<std::wstring> games;
  for (int i = 2; i < argc; ++i) {
    if (!SafeGameExecutable(argv[i]))
      return 1;
    games.emplace_back(argv[i]);
  }
  const auto running = [&] {
    return weasel_update::IsGameProcessRunning(games);
  };
  if (running())
    return 0;
  File lock(
      CreateMutexW(nullptr, TRUE, L"Local\\Kulahala.Weasel.ManualDownload"),
      CloseHandle);
  if (!lock || GetLastError() == ERROR_ALREADY_EXISTS)
    return 0;
  const auto init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(init))
    return 1;
  const auto finish = [](void*) { CoUninitialize(); };
  const std::unique_ptr<void, decltype(finish)> com(reinterpret_cast<void*>(1),
                                                    finish);
  const bool chinese = PRIMARYLANGID(GetThreadUILanguage()) == LANG_CHINESE;
  const auto title =
      chinese ? L"\u5c0f\u72fc\u6beb\u66f4\u65b0" : L"Weasel update";
  const auto fail = [&] {
    if (!running() &&
        MessageBoxW(nullptr,
                    chinese
                        ? L"\u65e0\u6cd5\u5b8c\u6210\u4e0b\u8f7d\u6216\u6821"
                          L"\u9a8c\u3002"
                          L"\u6253\u5f00\u53d1\u5e03\u9875\u5417\uff1f"
                        : L"Download or verification failed. Open releases?",
                    title, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES)
      ShellExecuteW(nullptr, L"open", update_toast::sender::kReleasePage,
                    nullptr, nullptr, SW_SHOWNORMAL);
    return 1;
  };

  Microsoft::WRL::ComPtr<IProgressDialog> progress;
  if (FAILED(CoCreateInstance(CLSID_ProgressDialog, nullptr,
                              CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(progress.GetAddressOf()))))
    return fail();
  progress->SetTitle(title);
  progress->SetLine(1,
                    chinese
                        ? L"\u4e0b\u8f7d\u5e76\u6821\u9a8c\u6b63\u5f0f\u7248"
                        : L"Downloading and verifying stable release",
                    FALSE, nullptr);
  if (FAILED(progress->StartProgressDialog(
          nullptr, nullptr, PROGDLG_NOTIME | PROGDLG_NOMINIMIZE, nullptr)))
    return fail();
  ULONGLONG last_poll = 0;
  const auto tick = [&](size_t bytes, size_t limit) {
    const auto now = GetTickCount64();
    if (bytes && now - last_poll < 200)
      return;
    if (progress->HasUserCancelled())
      throw Cancelled{};
    if (now - last_poll >= 1000 || !bytes) {
      if (running())
        throw GameRunning{};
      last_poll = now;
    }
    progress->SetProgress64(bytes, limit);
  };
  StagedInstaller staged;
  try {
    const auto current = ParseVersion(WEASEL_VERSION);
    if (!current)
      Fail();
    const auto json =
        Get(L"https://api.github.com/repos/Kulahala/weasel/releases/latest",
            true, 512 * 1024, tick);
    const auto asset = ReadRelease(json, *current);
    if (!asset) {
      progress->StopProgressDialog();
      if (!running())
        MessageBoxW(nullptr,
                    chinese
                        ? L"\u5df2\u662f\u6700\u65b0\u6b63\u5f0f\u7248\u3002"
                        : L"No newer stable version.",
                    title, MB_OK | MB_ICONINFORMATION);
      return 0;
    }
    auto data = Get(WideAscii(asset->url), false,
                    static_cast<size_t>(asset->size), tick);
    if (progress->HasUserCancelled())
      throw Cancelled{};
    if (running())
      throw GameRunning{};
    if (!Matches(*asset, data))
      Fail();
    Stage(staged, *asset, data);
    progress->StopProgressDialog();
    if (running())
      return 0;
    const auto question =
        WideAscii(asset->tag) +
        (chinese
             ? L"\u5df2\u4e0b\u8f7d\u5e76\u901a\u8fc7 SHA-256 "
               L"\u6821\u9a8c\u3002"
               L"\n\u73b0\u5728\u542f\u52a8\u5b89\u88c5\u5668\u5417\uff1f"
             : L" downloaded and SHA-256 verified.\nStart the installer now?");
    if (MessageBoxW(nullptr, question.c_str(), title,
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONINFORMATION) != IDYES ||
        running())
      return 0;
    // Hold the path open against writes/deletion, and compare staged bytes
    // again, after the confirmation, before handing it off to the shell.
    File verified(
        CreateFileW(staged.file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr),
        CloseHandle);
    if (verified.get() == INVALID_HANDLE_VALUE) {
      verified.release();
      Fail();
    }
    std::array<char, 16384> buf{};
    size_t offset = 0;
    for (;;) {
      DWORD count = 0;
      if (!ReadFile(verified.get(), buf.data(), static_cast<DWORD>(buf.size()),
                    &count, nullptr) ||
          count > data.size() - offset ||
          data.compare(offset, count, buf.data(), count) != 0)
        Fail();
      if (!count)
        break;
      offset += count;
    }
    if (offset != data.size())
      Fail();
    if (running())
      return 0;
    SHELLEXECUTEINFOW exec{};
    exec.cbSize = sizeof(exec);
    exec.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    exec.lpVerb = L"open";
    exec.lpFile = staged.file.c_str();
    exec.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&exec))
      return GetLastError() == ERROR_CANCELLED ? 0 : fail();
    // Do not wait for setup: this is the installed WeaselDeployer.exe,
    // which setup itself must replace. The installer checks for any remaining
    // file lock before removing existing files.
    File process(exec.hProcess, CloseHandle);
    staged.ReleaseToInstaller();
    return 0;
  } catch (const Cancelled&) {
    progress->StopProgressDialog();
    return 0;
  } catch (const GameRunning&) {
    progress->StopProgressDialog();
    return 0;
  } catch (...) {
    progress->StopProgressDialog();
    return fail();
  }
}
}  // namespace weasel::manual_update
