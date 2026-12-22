#pragma once

#include "WeaselPublicDictionaryNames.h"
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace weasel::public_dictionary {
namespace fs = std::filesystem;

inline constexpr size_t kTableLimit = 64 * 1024 * 1024;
inline void Require(bool ok, const char* reason) {
  if (!ok)
    throw std::runtime_error(reason);
}

inline void NoReparse(const fs::path& path) {
  for (auto item = fs::absolute(path); !item.empty();) {
    const auto attrs = GetFileAttributesW(item.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES)
      Require(!(attrs & FILE_ATTRIBUTE_REPARSE_POINT), "reparse point");
    auto parent = item.parent_path();
    if (parent == item)
      break;
    item = parent;
  }
}

inline std::string ReadBounded(const fs::path& path, size_t max) {
  NoReparse(path);
  Require(fs::is_regular_file(path), "not a regular file");
  const auto size = fs::file_size(path);
  Require(size && size <= max, "invalid file size");
  std::ifstream input(path, std::ios::binary);
  std::string bytes(static_cast<size_t>(size), '\0');
  input.read(bytes.data(), bytes.size());
  Require(input.gcount() == static_cast<std::streamsize>(bytes.size()) &&
              input.peek() == std::ifstream::traits_type::eof(),
          "file changed while reading");
  return bytes;
}

inline std::string GitBlobId(std::string_view bytes) {
  // Git identity check only: HTTPS transport authenticates repository metadata.
  BCRYPT_ALG_HANDLE provider{};
  Require(BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA1_ALGORITHM, nullptr,
                                      0) == 0,
          "hash open failed");
  const auto close = [](void* p) { BCryptCloseAlgorithmProvider(p, 0); };
  std::unique_ptr<void, decltype(close)> provider_guard(provider, close);
  DWORD length{}, written{};
  Require(BCryptGetProperty(provider, BCRYPT_OBJECT_LENGTH,
                            reinterpret_cast<PUCHAR>(&length), sizeof(length),
                            &written, 0) == 0 &&
              written == sizeof(length) && length && length <= 64 * 1024,
          "hash object size failed");
  std::vector<UCHAR> object(length);
  BCRYPT_HASH_HANDLE hash{};
  Require(BCryptCreateHash(provider, &hash, object.data(), length, nullptr, 0,
                           0) == 0,
          "hash creation failed");
  const auto destroy = [](void* p) { BCryptDestroyHash(p); };
  std::unique_ptr<void, decltype(destroy)> hash_guard(hash, destroy);
  auto head = "blob " + std::to_string(bytes.size()) + '\0';
  std::array<UCHAR, 20> digest{};
  Require(
      BCryptHashData(hash, reinterpret_cast<PUCHAR>(head.data()),
                     static_cast<ULONG>(head.size()), 0) == 0 &&
          BCryptHashData(
              hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
              static_cast<ULONG>(bytes.size()), 0) == 0 &&
          BCryptFinishHash(hash, digest.data(),
                           static_cast<ULONG>(digest.size()), 0) == 0,
      "hash calculation failed");
  constexpr char kHex[] = "0123456789abcdef";
  std::string result;
  for (auto c : digest) {
    result += kHex[c >> 4];
    result += kHex[c & 15];
  }
  return result;
}

inline bool DictionaryType(std::string_view name, std::string_view bytes) {
  if (bytes.find('\0') != std::string_view::npos ||
      !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                           static_cast<int>(bytes.size()), nullptr, 0))
    return false;
  std::istringstream lines{std::string(bytes.substr(0, 1024 * 1024))};
  const auto expected = name.substr(0, name.find('.'));
  bool start = false, match = false;
  for (std::string line; std::getline(lines, line);) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line == "---") {
      if (start)
        return false;
      start = true;
    } else if (start && line.rfind("name:", 0) == 0) {
      line.erase(0, 5);
      const auto first = line.find_first_not_of(" \t");
      const auto last = line.find_last_not_of(" \t");
      if (first == std::string::npos)
        return false;
      auto value = line.substr(first, last - first + 1);
      if (value.size() >= 2 &&
          ((value.front() == '"' && value.back() == '"') ||
           (value.front() == '\'' && value.back() == '\'')))
        value = value.substr(1, value.size() - 2);
      if (match || value != expected)
        return false;
      match = true;
    } else if (start && line == "...") {
      return match;
    }
  }
  return false;
}

struct Snapshot {
  std::string commit;
  Digests blobs;
  std::array<size_t, kNames.size()> sizes{};
};

inline void VerifyTable(size_t i,
                        const std::string& bytes,
                        const Snapshot& expected) {
  Require(bytes.size() == expected.sizes.at(i) && bytes.size() <= kTableLimit &&
              bytes.size() > 0,
          "size mismatch");
  Require(IsBlobId(expected.blobs.at(i)) &&
              GitBlobId(bytes) == expected.blobs.at(i),
          "Git blob mismatch");
  Require(DictionaryType(kNames.at(i), bytes), "not the expected dictionary");
}

inline bool MatchesCheckoutBlob(std::string_view bytes, std::string_view id) {
  if (!IsBlobId(id))
    return false;
  if (GitBlobId(bytes) == id)
    return true;
  if (bytes.find("\r\n") == std::string_view::npos)
    return false;
  std::string lf;
  lf.reserve(bytes.size());
  for (size_t i = 0; i < bytes.size(); ++i) {
    if (bytes[i] == '\r' && i + 1 < bytes.size() && bytes[i + 1] == '\n')
      continue;
    lf += bytes[i];
  }
  return GitBlobId(lf) == id;
}

inline void VerifyEffectiveBaseline(const fs::path& shared,
                                    const fs::path& profile,
                                    const Digests& baseline) {
  NoReparse(shared);
  NoReparse(profile);
  for (size_t i = 0; i < kNames.size(); ++i) {
    const auto rel = fs::path("cn_dicts") / kNames[i];
    const auto local = profile / rel;
    NoReparse(local);
    // Do not replace profile files. A local table with different bytes
    // shadows the shared generation and makes this update unsafe.
    if (fs::exists(local))
      throw std::runtime_error(
          "profile shadows a public table; no profiles modified");
    Require(MatchesCheckoutBlob(ReadBounded(shared / rel, kTableLimit),
                                baseline[i]),
            "shared table is not the trusted baseline");
  }
}

inline void WriteExclusive(const fs::path& path, std::string_view data) {
  NoReparse(path);
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  Require(handle != INVALID_HANDLE_VALUE, "cannot create staged file");
  DWORD written{};
  const bool ok =
      WriteFile(handle, data.data(), static_cast<DWORD>(data.size()), &written,
                nullptr) &&
      written == data.size() && FlushFileBuffers(handle);
  CloseHandle(handle);
  Require(ok, "cannot persist staged file");
}

// 'generation' must be a fresh directory outside installed/user/synced data.
// Fetch receives only allowlisted file names and the pinned commit.
template <typename Fetch, typename Preflight>
void Stage(const fs::path& generation,
           const Snapshot& snapshot,
           Fetch fetch,
           Preflight preflight) {
  Require(IsBlobId(snapshot.commit), "invalid commit");
  NoReparse(generation);
  Require(fs::create_directory(generation), "generation already exists");
  Require(fs::create_directory(generation / "cn_dicts"),
          "failed creating staging directory");
  std::string manifest;
  for (size_t i = 0; i < kNames.size(); ++i) {
    Require(snapshot.sizes[i] > 0 && snapshot.sizes[i] <= kTableLimit,
            "advertised size limit exceeded");
    Require(IsBlobId(snapshot.blobs[i]), "malformed advertised blob ID");
    const auto bytes = fetch(snapshot.commit, kNames[i], snapshot.sizes[i]);
    VerifyTable(i, bytes, snapshot);
    WriteExclusive(generation / "cn_dicts" / kNames[i], bytes);
    manifest += std::string(kNames[i]) + ' ' + snapshot.blobs[i] + '\n';
  }
  WriteExclusive(generation / "rime-ice-public-tables.txt", manifest);
  Require(preflight(generation), "isolated preflight failed");
  WriteExclusive(generation / "ready", snapshot.commit);
}

// Atomic pointer replacement for consumers that explicitly support generations.
// Nothing touches the live profile or compiled dictionaries in this core.
inline void PublishReady(const fs::path& generation,
                         const Snapshot& snapshot,
                         const fs::path& state_dir) {
  NoReparse(state_dir);
  Require(generation.parent_path() == state_dir &&
              generation.filename().string() == snapshot.commit,
          "generation outside state directory");
  Require(ReadBounded(generation / "ready", 40) == snapshot.commit,
          "generation has not passed preflight");
  for (size_t i = 0; i < kNames.size(); ++i)
    VerifyTable(i,
                ReadBounded(generation / "cn_dicts" / kNames[i], kTableLimit),
                snapshot);
  const auto staged =
      state_dir / (L"active.new." + std::to_wstring(GetCurrentProcessId()) +
                   L"." + std::to_wstring(GetTickCount64()));
  const auto active = state_dir / "active";
  NoReparse(active);
  WriteExclusive(staged, snapshot.commit);
  Require(MoveFileExW(staged.c_str(), active.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
          "atomic pointer replace failed");
}

// Bind to the installed data and engine, not just a version label reused by
// test installers. Enumerate relative names first for deterministic identity.
inline std::string InstalledFingerprint(const fs::path& installed) {
  NoReparse(installed);
  std::vector<fs::path> files;
  for (const auto& entry : fs::recursive_directory_iterator(installed)) {
    NoReparse(entry.path());
    if (entry.is_regular_file())
      files.push_back(entry.path());
    else
      Require(entry.is_directory(), "unexpected installation data entry");
  }
  for (const auto& extra :
       {installed.parent_path() / "rime.dll",
        installed.parent_path() / "ime-ort-runtime" / "onnxruntime.dll"}) {
    NoReparse(extra);
    if (fs::exists(extra))
      files.push_back(extra);
  }
  Require(files.size() <= 3000, "too many installation assets");
  std::sort(files.begin(), files.end());
  std::string inventory;
  size_t aggregate = 0;
  for (const auto& file : files) {
    const auto bytes = ReadBounded(file, kTableLimit);
    Require(bytes.size() < (512ull * 1024 * 1024) - aggregate,
            "installation data exceeds update limit");
    aggregate += bytes.size();
    inventory +=
        file.lexically_relative(installed.parent_path()).generic_u8string();
    inventory += '\0';
    inventory += GitBlobId(bytes);
  }
  return GitBlobId(inventory);
}

// Return installation data on a missing, invalid, version-mismatched,
// profile-shadowed or incomplete generation. No persistent state is changed.
inline fs::path ResolveGeneration(const fs::path& installed,
                                  const fs::path& profile,
                                  const fs::path& state,
                                  std::string_view release) {
  try {
    const auto id = ReadBounded(state / "active", 40);
    Require(IsBlobId(id), "invalid pointer");
    const auto generation = state / id;
    Require(ReadBounded(generation / "ready", 40) == id,
            "incomplete generation");
    Require(ReadBounded(generation / "base-release", 256) == release,
            "generation belongs to a different installation version");
    Require(ReadBounded(generation / "base-fingerprint", 40) ==
                InstalledFingerprint(installed),
            "generation belongs to different schema, model or core assets");
    const auto read_manifest = [](const fs::path& p) {
      std::istringstream stream(ReadBounded(p, 4096));
      Digests result;
      for (size_t i = 0; i < kNames.size(); ++i) {
        std::string name;
        Require(bool(stream >> name >> result[i]) && name == kNames[i] &&
                    IsBlobId(result[i]),
                "invalid public table manifest");
      }
      std::string extra;
      Require(!(stream >> extra) && stream.eof(), "excess manifest entries");
      return result;
    };
    Require(ReadBounded(generation / "profile-id", 40) ==
                GitBlobId(fs::absolute(profile).lexically_normal().u8string()),
            "generation belongs to a different profile");
    const auto base = read_manifest(installed / "rime-ice-public-tables.txt");
    VerifyEffectiveBaseline(installed, profile, base);
    const auto current =
        read_manifest(generation / "rime-ice-public-tables.txt");
    for (size_t i = 0; i < kNames.size(); ++i) {
      const auto body =
          ReadBounded(generation / "cn_dicts" / kNames[i], kTableLimit);
      Require(GitBlobId(body) == current[i] && DictionaryType(kNames[i], body),
              "corrupt generation");
    }
    for (auto name : {"rime_ice.dict.yaml", "rime_ice.schema.yaml",
                      "weasel.yaml", "default.yaml"}) {
      Require(ReadBounded(generation / name, 1024 * 1024) ==
                  ReadBounded(installed / name, 1024 * 1024),
              "shared configuration not preserved");
    }
    return generation;
  } catch (...) {
    return installed;
  }
}

}  // namespace weasel::public_dictionary
