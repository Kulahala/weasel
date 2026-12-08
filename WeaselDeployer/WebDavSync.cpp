#include "stdafx.h"
#include "WebDavSync.h"
#include "Configurator.h"
#include "WebDavSnapshotSync.h"

#include <WeaselUtility.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <bcrypt.h>

#pragma warning(disable : 4996)
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/xml_parser.hpp>
#pragma warning(default : 4996)

#include <algorithm>
#include <cctype>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif

namespace fs = std::filesystem;

namespace {

constexpr LPCWSTR kWeaselRegKey = L"Software\\Rime\\Weasel";
constexpr char kSharedConfigPrefix[] = "shared_config";
constexpr char kSharedManifestRel[] = "shared_config/manifest.json";
constexpr wchar_t kAutoPairRulesFeedUrl[] =
    L"https://raw.githubusercontent.com/Kulahala/weasel/master/update/"
    L"autopair_rules.json";

struct RemoteEntry {
  std::string sha256;
  uint64_t size = 0;
  double updated_at = 0.0;
  std::string updated_by;
};

struct HttpResponse {
  DWORD status = 0;
  std::string body;
  bool body_complete = false;
};

struct ParsedBaseUrl {
  bool valid = false;
  bool https = true;
  std::wstring host;
  INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
  std::wstring base_path;  // Always starts and ends with '/'
};

std::wstring TrimWide(const std::wstring& s) {
  size_t b = 0;
  while (b < s.size() && std::iswspace(s[b]))
    ++b;
  size_t e = s.size();
  while (e > b && std::iswspace(s[e - 1]))
    --e;
  return s.substr(b, e - b);
}

std::string TrimAscii(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b])))
    ++b;
  size_t e = s.size();
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
    --e;
  return s.substr(b, e - b);
}

std::wstring NormalizeBaseUrl(std::wstring url) {
  url = TrimWide(url);
  if (!url.empty() && url.back() != L'/') {
    url.push_back(L'/');
  }
  return url;
}

std::wstring ReadRegistryWideString(LPCWSTR value_name) {
  DWORD type = 0;
  DWORD bytes = 0;
  LSTATUS st = RegGetValueW(HKEY_CURRENT_USER, kWeaselRegKey, value_name,
                            RRF_RT_REG_SZ, &type, nullptr, &bytes);
  if (st != ERROR_SUCCESS || type != REG_SZ || bytes < sizeof(wchar_t)) {
    return L"";
  }
  std::wstring buf(bytes / sizeof(wchar_t), L'\0');
  st = RegGetValueW(HKEY_CURRENT_USER, kWeaselRegKey, value_name, RRF_RT_REG_SZ,
                    &type, buf.data(), &bytes);
  if (st != ERROR_SUCCESS) {
    return L"";
  }
  if (!buf.empty() && buf.back() == L'\0') {
    buf.pop_back();
  }
  return buf.c_str();
}

bool WriteRegistryWideString(LPCWSTR value_name, const std::wstring& val) {
  HKEY hKey = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kWeaselRegKey, 0, NULL,
                      REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &hKey,
                      NULL) != ERROR_SUCCESS) {
    return false;
  }
  const DWORD bytes = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
  const LSTATUS st =
      RegSetValueExW(hKey, value_name, 0, REG_SZ,
                     reinterpret_cast<const BYTE*>(val.c_str()), bytes);
  RegCloseKey(hKey);
  return st == ERROR_SUCCESS;
}

std::wstring Base64Encode(const BYTE* data, DWORD size) {
  if (!data || size == 0)
    return L"";
  DWORD chars = 0;
  if (!CryptBinaryToStringW(data, size,
                            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, NULL,
                            &chars) ||
      chars == 0) {
    return L"";
  }
  std::wstring out(chars, L'\0');
  if (!CryptBinaryToStringW(data, size,
                            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                            out.data(), &chars)) {
    return L"";
  }
  while (!out.empty() && out.back() == L'\0')
    out.pop_back();
  return out;
}

bool Base64Decode(const std::wstring& b64, std::vector<BYTE>& out) {
  if (b64.empty()) {
    out.clear();
    return true;
  }
  DWORD bytes = 0;
  if (!CryptStringToBinaryW(b64.c_str(), static_cast<DWORD>(b64.size()),
                            CRYPT_STRING_BASE64, NULL, &bytes, NULL, NULL) ||
      bytes == 0) {
    return false;
  }
  out.resize(bytes);
  if (!CryptStringToBinaryW(b64.c_str(), static_cast<DWORD>(b64.size()),
                            CRYPT_STRING_BASE64, out.data(), &bytes, NULL,
                            NULL)) {
    out.clear();
    return false;
  }
  out.resize(bytes);
  return true;
}

std::wstring ProtectPasswordToBase64(const std::wstring& plain) {
  if (plain.empty())
    return L"";
  std::string utf8 = wtou8(plain);
  DATA_BLOB in_blob{};
  in_blob.pbData = reinterpret_cast<BYTE*>(utf8.data());
  in_blob.cbData = static_cast<DWORD>(utf8.size());
  DATA_BLOB out_blob{};
  if (!CryptProtectData(&in_blob, L"WeaselWebDavPassword", NULL, NULL, NULL,
                        CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
    return L"";
  }
  std::wstring encoded = Base64Encode(out_blob.pbData, out_blob.cbData);
  LocalFree(out_blob.pbData);
  return encoded;
}

std::wstring UnprotectPasswordFromBase64(const std::wstring& encoded) {
  if (encoded.empty())
    return L"";
  std::vector<BYTE> cipher;
  if (!Base64Decode(encoded, cipher) || cipher.empty())
    return L"";
  DATA_BLOB in_blob{};
  in_blob.pbData = cipher.data();
  in_blob.cbData = static_cast<DWORD>(cipher.size());
  DATA_BLOB out_blob{};
  if (!CryptUnprotectData(&in_blob, NULL, NULL, NULL, NULL,
                          CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
    return L"";
  }
  std::string utf8(reinterpret_cast<const char*>(out_blob.pbData),
                   out_blob.cbData);
  SecureZeroMemory(out_blob.pbData, out_blob.cbData);
  LocalFree(out_blob.pbData);
  return u8tow(utf8);
}

std::string UrlEncodePath(const std::string& rel) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(rel.size() * 2);
  for (unsigned char c : rel) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~' || c == '/') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[(c >> 4) & 0x0F]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

int HexDigit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

std::string UrlDecodePath(const std::string& input) {
  std::string out;
  out.reserve(input.size());
  for (size_t i = 0; i < input.size(); ++i) {
    if (input[i] == '%' && i + 2 < input.size()) {
      int hi = HexDigit(input[i + 1]);
      int lo = HexDigit(input[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(input[i]);
  }
  return out;
}

ParsedBaseUrl ParseBaseUrl(const std::wstring& raw_url) {
  ParsedBaseUrl parsed;
  std::wstring url = NormalizeBaseUrl(raw_url);
  if (url.empty())
    return parsed;

  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host_buf[256] = {0};
  wchar_t path_buf[1024] = {0};
  uc.lpszHostName = host_buf;
  uc.dwHostNameLength = _countof(host_buf);
  uc.lpszUrlPath = path_buf;
  uc.dwUrlPathLength = _countof(path_buf);

  if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
    return parsed;
  }
  if (uc.nScheme != INTERNET_SCHEME_HTTPS &&
      uc.nScheme != INTERNET_SCHEME_HTTP) {
    return parsed;
  }
  parsed.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
  parsed.host.assign(uc.lpszHostName, uc.dwHostNameLength);
  parsed.port = uc.nPort;
  std::string decoded_base =
      UrlDecodePath(wtou8(std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength)));
  if (decoded_base.empty() || decoded_base.front() != '/') {
    decoded_base.insert(decoded_base.begin(), '/');
  }
  if (decoded_base.back() != '/') {
    decoded_base.push_back('/');
  }
  parsed.base_path = u8tow(UrlEncodePath(decoded_base));
  parsed.valid = !parsed.host.empty();
  return parsed;
}

std::string LocalXmlName(const std::string& tag) {
  const size_t colon = tag.rfind(':');
  return colon == std::string::npos ? tag : tag.substr(colon + 1);
}

class WebDavHttpClient {
 public:
  WebDavHttpClient(const ParsedBaseUrl& base,
                   const std::wstring& user,
                   const std::wstring& pass)
      : base_(base) {
    session_ = WinHttpOpen(L"WeaselWebDavSync/1.0",
                           WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session_) {
      WinHttpSetTimeouts(session_, 10000, 10000, 20000, 30000);
      connect_ = WinHttpConnect(session_, base_.host.c_str(), base_.port, 0);
    }
    if (!user.empty() || !pass.empty()) {
      std::string raw = wtou8(user) + ":" + wtou8(pass);
      auth_header_ = L"Authorization: Basic " +
                     Base64Encode(reinterpret_cast<const BYTE*>(raw.data()),
                                  static_cast<DWORD>(raw.size())) +
                     L"\r\n";
      SecureZeroMemory(raw.data(), raw.size());
    }
  }

  ~WebDavHttpClient() {
    if (connect_)
      WinHttpCloseHandle(connect_);
    if (session_)
      WinHttpCloseHandle(session_);
  }

  bool Ready() const { return base_.valid && session_ && connect_; }

  HttpResponse Request(const std::wstring& method,
                       const std::string& rel_path,
                       const std::string& body = "",
                       const std::wstring& extra_headers = L"",
                       int retries = 2) {
    HttpResponse res;
    if (!Ready())
      return res;

    const std::string clean_rel = (!rel_path.empty() && rel_path.front() == '/')
                                      ? rel_path.substr(1)
                                      : rel_path;
    const std::wstring object_path =
        base_.base_path + u8tow(UrlEncodePath(clean_rel));

    std::wstring headers = auth_header_ + extra_headers;
    for (int attempt = 0; attempt <= retries; ++attempt) {
      res = SendOnce(method, object_path, body, headers);
      if ((res.status == 0 || res.status == 503) && attempt < retries) {
        Sleep(1500U * static_cast<DWORD>(attempt + 1));
        continue;
      }
      break;
    }
    return res;
  }

  bool EnsureDir(const std::string& rel_dir) {
    std::string trimmed = rel_dir;
    while (!trimmed.empty() && trimmed.front() == '/')
      trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && trimmed.back() == '/')
      trimmed.pop_back();

    std::string accum;
    size_t pos = 0;
    while (pos <= trimmed.size()) {
      const size_t slash = trimmed.find('/', pos);
      const std::string seg = (slash == std::string::npos)
                                  ? trimmed.substr(pos)
                                  : trimmed.substr(pos, slash - pos);
      if (!seg.empty()) {
        accum += seg + "/";
        if (ensured_dirs_.find(accum) == ensured_dirs_.end()) {
          HttpResponse r = Request(L"MKCOL", accum);
          if (r.status == 201 || r.status == 405 || r.status == 200) {
            ensured_dirs_.insert(accum);
          } else {
            return false;
          }
        }
      }
      if (slash == std::string::npos)
        break;
      pos = slash + 1;
    }
    if (trimmed.empty() && ensured_dirs_.find("") == ensured_dirs_.end()) {
      HttpResponse r = Request(L"MKCOL", "");
      if (r.status == 201 || r.status == 405 || r.status == 200) {
        ensured_dirs_.insert("");
      }
    }
    return true;
  }

  bool UploadBytes(const std::string& rel_path, const std::string& data) {
    const size_t slash = rel_path.rfind('/');
    if (slash != std::string::npos) {
      if (!EnsureDir(rel_path.substr(0, slash)))
        return false;
    } else {
      EnsureDir("");
    }
    HttpResponse r = Request(L"PUT", rel_path, data,
                             L"Content-Type: application/octet-stream\r\n");
    Sleep(120);
    return r.status == 200 || r.status == 201 || r.status == 204;
  }

  bool ListRemoteFiles(
      const std::set<std::string>& skip_top_dirs,
      std::map<std::string, std::optional<uint64_t>>& files_out) {
    files_out.clear();
    const std::string base_path_utf8 = UrlDecodePath(wtou8(base_.base_path));
    std::vector<std::string> queue;
    queue.push_back("");

    while (!queue.empty()) {
      std::string curr_rel = queue.front();
      queue.erase(queue.begin());
      if (!curr_rel.empty() && curr_rel.back() != '/')
        curr_rel.push_back('/');

      HttpResponse r = Request(L"PROPFIND", curr_rel, "", L"Depth: 1\r\n");
      if (r.status != 207 || !r.body_complete || r.body.empty())
        return false;

      boost::property_tree::ptree pt;
      try {
        std::istringstream iss(r.body);
        boost::property_tree::read_xml(iss, pt);
      } catch (const std::exception&) {
        return false;
      }

      const boost::property_tree::ptree* multistatus = nullptr;
      for (const auto& kv : pt) {
        if (LocalXmlName(kv.first) == "multistatus") {
          multistatus = &kv.second;
          break;
        }
      }

      if (!multistatus)
        return false;

      for (const auto& resp : *multistatus) {
        if (LocalXmlName(resp.first) != "response")
          continue;

        std::string href;
        bool is_col = false;
        std::optional<uint64_t> size;

        std::vector<const boost::property_tree::ptree*> stack;
        stack.push_back(&resp.second);
        while (!stack.empty()) {
          const auto* cur = stack.back();
          stack.pop_back();
          for (const auto& child : *cur) {
            const std::string lname = LocalXmlName(child.first);
            if (lname == "href" && href.empty()) {
              href = TrimAscii(child.second.data());
            } else if (lname == "collection") {
              is_col = true;
            } else if (lname == "getcontentlength") {
              const std::string len_str = TrimAscii(child.second.data());
              if (!len_str.empty() && len_str.find_first_not_of("0123456789") ==
                                          std::string::npos) {
                try {
                  size = std::stoull(len_str);
                } catch (const std::exception&) {
                  size.reset();
                }
              }
            }
            if (!child.second.empty()) {
              stack.push_back(&child.second);
            }
          }
        }

        if (href.empty())
          continue;

        std::string decoded_path = ExtractDecodedPath(href);
        std::string norm_curr = base_path_utf8 + curr_rel;
        if (StripTrailingSlash(decoded_path) == StripTrailingSlash(norm_curr)) {
          continue;
        }
        if (decoded_path.size() <= base_path_utf8.size() ||
            decoded_path.compare(0, base_path_utf8.size(), base_path_utf8) !=
                0) {
          continue;
        }

        std::string rel = decoded_path.substr(base_path_utf8.size());
        while (!rel.empty() && rel.front() == '/')
          rel.erase(rel.begin());

        if (is_col) {
          std::string dir_rel = StripTrailingSlash(rel);
          if (curr_rel.empty() &&
              skip_top_dirs.find(dir_rel) != skip_top_dirs.end()) {
            continue;
          }
          if (!dir_rel.empty()) {
            queue.push_back(dir_rel + "/");
          }
        } else {
          files_out[rel] = size;
        }
      }
      Sleep(120);
    }
    return true;
  }

 private:
  static std::string StripTrailingSlash(std::string s) {
    while (s.size() > 1 && s.back() == '/')
      s.pop_back();
    return s;
  }

  static std::string ExtractDecodedPath(const std::string& href) {
    std::string work = href;
    if (work.compare(0, 7, "http://") == 0 ||
        work.compare(0, 8, "https://") == 0) {
      const size_t scheme_end = work.find("://");
      const size_t slash = work.find('/', scheme_end + 3);
      work = (slash == std::string::npos) ? "/" : work.substr(slash);
    }
    return UrlDecodePath(work);
  }

  HttpResponse SendOnce(const std::wstring& method,
                        const std::wstring& object_path,
                        const std::string& body,
                        const std::wstring& headers) {
    HttpResponse res;
    DWORD flags = base_.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(
        connect_, method.c_str(), object_path.c_str(), NULL, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req)
      return res;

    if (!headers.empty()) {
      WinHttpAddRequestHeaders(
          req, headers.c_str(), static_cast<DWORD>(headers.size()),
          WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    LPVOID opt_data =
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
    const DWORD body_len = static_cast<DWORD>(body.size());
    if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, opt_data,
                           body_len, body_len, 0) &&
        WinHttpReceiveResponse(req, NULL)) {
      DWORD status = 0;
      DWORD status_size = sizeof(status);
      if (WinHttpQueryHeaders(
              req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
              WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
              WINHTTP_NO_HEADER_INDEX)) {
        res.status = status;
      }

      for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail))
          break;
        if (avail == 0) {
          res.body_complete = true;
          break;
        }
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(req, chunk.data(), avail, &read) || read == 0)
          break;
        res.body.append(chunk.data(), read);
      }
    }

    WinHttpCloseHandle(req);
    return res;
  }

  ParsedBaseUrl base_;
  HINTERNET session_ = nullptr;
  HINTERNET connect_ = nullptr;
  std::wstring auth_header_;
  std::set<std::string> ensured_dirs_;
};

bool ReadFileBytes(const fs::path& path, std::string& out) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open())
    return false;
  std::ostringstream oss;
  oss << ifs.rdbuf();
  out = oss.str();
  return !ifs.bad();
}

bool WriteFileAtomic(const fs::path& path, const std::string& bytes) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec)
    return false;
  fs::path tmp = path;
  tmp += L".tmp";
  {
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
      return false;
    if (!bytes.empty()) {
      ofs.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    if (!ofs.good())
      return false;
  }
  return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) !=
         FALSE;
}

std::string Sha256Hex(const std::string& bytes) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD hash_obj_size = 0;
  DWORD data_len = 0;
  std::string hex;

  if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM,
                                              NULL, 0))) {
    return hex;
  }
  if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                                    reinterpret_cast<PUCHAR>(&hash_obj_size),
                                    sizeof(hash_obj_size), &data_len, 0))) {
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
  }

  std::vector<UCHAR> hash_obj(hash_obj_size);
  std::vector<UCHAR> digest(32, 0);
  if (NT_SUCCESS(BCryptCreateHash(alg, &hash, hash_obj.data(), hash_obj_size,
                                  NULL, 0, 0))) {
    const PUCHAR ptr =
        bytes.empty()
            ? reinterpret_cast<PUCHAR>(const_cast<char*>(""))
            : reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data()));
    if (NT_SUCCESS(
            BCryptHashData(hash, ptr, static_cast<ULONG>(bytes.size()), 0)) &&
        NT_SUCCESS(BCryptFinishHash(hash, digest.data(),
                                    static_cast<ULONG>(digest.size()), 0))) {
      static constexpr char kHex[] = "0123456789abcdef";
      hex.reserve(digest.size() * 2);
      for (UCHAR b : digest) {
        hex.push_back(kHex[(b >> 4) & 0x0F]);
        hex.push_back(kHex[b & 0x0F]);
      }
    }
    BCryptDestroyHash(hash);
  }
  BCryptCloseAlgorithmProvider(alg, 0);
  return hex;
}

double GetFileMtimeUnixSeconds(const fs::path& path) {
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
    return static_cast<double>(std::time(nullptr));
  }
  ULARGE_INTEGER ft{};
  ft.LowPart = data.ftLastWriteTime.dwLowDateTime;
  ft.HighPart = data.ftLastWriteTime.dwHighDateTime;
  constexpr ULONGLONG kEpochDiff100Ns = 116444736000000000ULL;
  if (ft.QuadPart < kEpochDiff100Ns)
    return 0.0;
  return static_cast<double>(ft.QuadPart - kEpochDiff100Ns) / 10000000.0;
}

std::string JsonEscape(const std::string& input) {
  std::ostringstream oss;
  for (unsigned char c : input) {
    switch (c) {
      case '"':
        oss << "\\\"";
        break;
      case '\\':
        oss << "\\\\";
        break;
      case '\b':
        oss << "\\b";
        break;
      case '\f':
        oss << "\\f";
        break;
      case '\n':
        oss << "\\n";
        break;
      case '\r':
        oss << "\\r";
        break;
      case '\t':
        oss << "\\t";
        break;
      default:
        if (c < 0x20) {
          oss << "\\u00" << std::hex << std::setw(2) << std::setfill('0')
              << static_cast<int>(c);
        } else {
          oss << static_cast<char>(c);
        }
        break;
    }
  }
  return oss.str();
}

std::string SerializeManifestJson(
    const std::map<std::string, RemoteEntry>& files) {
  std::ostringstream oss;
  oss << "{\n  \"files\": {\n";
  bool first = true;
  for (const auto& kv : files) {
    if (!first)
      oss << ",\n";
    first = false;
    oss << "    \"" << JsonEscape(kv.first) << "\": {\n"
        << "      \"sha256\": \"" << JsonEscape(kv.second.sha256) << "\",\n"
        << "      \"size\": " << kv.second.size << ",\n"
        << "      \"updated_at\": " << std::fixed << std::setprecision(6)
        << kv.second.updated_at << ",\n"
        << "      \"updated_by\": \"" << JsonEscape(kv.second.updated_by)
        << "\"\n"
        << "    }";
  }
  oss << "\n  },\n  \"version\": 1\n}\n";
  return oss.str();
}

std::string SerializeLocalStateJson(
    const std::map<std::string, std::string>& base_hashes) {
  std::ostringstream oss;
  oss << "{\n  \"files\": {\n";
  bool first = true;
  for (const auto& kv : base_hashes) {
    if (!first)
      oss << ",\n";
    first = false;
    oss << "    \"" << JsonEscape(kv.first) << "\": \"" << JsonEscape(kv.second)
        << "\"";
  }
  oss << "\n  }\n}\n";
  return oss.str();
}

bool ParseManifestJson(const std::string& body,
                       std::map<std::string, RemoteEntry>& out) {
  out.clear();
  try {
    std::istringstream iss(body);
    boost::property_tree::ptree pt;
    boost::property_tree::read_json(iss, pt);
    auto files_opt = pt.get_child_optional("files");
    if (!files_opt)
      return true;
    for (const auto& kv : *files_opt) {
      RemoteEntry entry;
      entry.sha256 = kv.second.get<std::string>("sha256", "");
      const std::string size_str = kv.second.get<std::string>("size", "0");
      try {
        entry.size = std::stoull(size_str);
      } catch (...) {
        entry.size = 0;
      }
      const std::string ts_str = kv.second.get<std::string>("updated_at", "0");
      try {
        entry.updated_at = std::stod(ts_str);
      } catch (...) {
        entry.updated_at = 0.0;
      }
      entry.updated_by = kv.second.get<std::string>("updated_by", "");
      if (!entry.sha256.empty()) {
        out[kv.first] = std::move(entry);
      }
    }
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void LoadLocalStateJson(const fs::path& state_path,
                        std::map<std::string, std::string>& out) {
  out.clear();
  std::string body;
  if (!ReadFileBytes(state_path, body))
    return;
  try {
    std::istringstream iss(body);
    boost::property_tree::ptree pt;
    boost::property_tree::read_json(iss, pt);
    auto files_opt = pt.get_child_optional("files");
    if (!files_opt)
      return;
    for (const auto& kv : *files_opt) {
      const std::string val = kv.second.get_value<std::string>("");
      if (!val.empty()) {
        out[kv.first] = val;
      }
    }
  } catch (const std::exception&) {
  }
}

std::string ReadInstallationId(const fs::path& user_dir) {
  const fs::path inst_file = user_dir / L"installation.yaml";
  std::ifstream ifs(inst_file);
  if (!ifs.is_open())
    return "unknown_device";
  std::string line;
  while (std::getline(ifs, line)) {
    std::string trimmed = TrimAscii(line);
    constexpr char kKey[] = "installation_id:";
    if (trimmed.compare(0, sizeof(kKey) - 1, kKey) == 0) {
      std::string val = TrimAscii(trimmed.substr(sizeof(kKey) - 1));
      if (val.size() >= 2 && ((val.front() == '"' && val.back() == '"') ||
                              (val.front() == '\'' && val.back() == '\''))) {
        val = val.substr(1, val.size() - 2);
      }
      if (!val.empty())
        return val;
    }
  }
  return "unknown_device";
}

bool EndsWithInsensitive(const std::wstring& s, const std::wstring& suffix) {
  if (s.size() < suffix.size())
    return false;
  return _wcsicmp(s.c_str() + (s.size() - suffix.size()), suffix.c_str()) == 0;
}

std::vector<std::string> CollectSharedConfigFiles(const fs::path& user_dir) {
  std::set<std::string> rels;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(user_dir, ec)) {
    if (!entry.is_regular_file(ec))
      continue;
    const std::wstring fname = entry.path().filename().wstring();
    if (EndsWithInsensitive(fname, L".custom.yaml")) {
      rels.insert(wtou8(fname));
    }
  }
  for (const char* fixed : {"custom_phrase.txt", "rime_ice.dict.yaml",
                            "cn_dicts/shouxin.dict.yaml"}) {
    if (fs::is_regular_file(user_dir / u8tow(fixed), ec)) {
      rels.insert(fixed);
    }
  }
  const fs::path lua_dir = user_dir / L"lua";
  if (fs::is_directory(lua_dir, ec)) {
    for (const auto& entry : fs::recursive_directory_iterator(lua_dir, ec)) {
      if (!entry.is_regular_file(ec))
        continue;
      if (EndsWithInsensitive(entry.path().filename().wstring(), L".lua")) {
        std::string rel =
            wtou8(fs::relative(entry.path(), user_dir, ec).wstring());
        std::replace(rel.begin(), rel.end(), '\\', '/');
        if (!rel.empty()) {
          rels.insert(std::move(rel));
        }
      }
    }
  }
  return std::vector<std::string>(rels.begin(), rels.end());
}

void BackupLocalConfig(const fs::path& user_dir,
                       const fs::path& backup_root,
                       const std::string& rel) {
  const fs::path src = user_dir / u8tow(rel);
  std::error_code ec;
  if (!fs::is_regular_file(src, ec))
    return;

  const std::time_t now = std::time(nullptr);
  std::tm tm_now{};
  localtime_s(&tm_now, &now);
  wchar_t stamp[32] = {0};
  wcsftime(stamp, _countof(stamp), L"%Y%m%d_%H%M%S", &tm_now);

  const fs::path dst =
      backup_root / (std::wstring(stamp) + L"_before_pull") / u8tow(rel);
  fs::create_directories(dst.parent_path(), ec);
  fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);

  std::vector<fs::path> dirs;
  for (const auto& entry : fs::directory_iterator(backup_root, ec)) {
    if (entry.is_directory(ec))
      dirs.push_back(entry.path());
  }
  std::sort(dirs.begin(), dirs.end());
  while (dirs.size() > 20) {
    fs::remove_all(dirs.front(), ec);
    dirs.erase(dirs.begin());
  }
}

void SaveLastSyncStatus(bool ok, const std::wstring& msg) {
  if (ok) {
    SetWeaselRegistryQword(L"WebDavLastSyncTime",
                           static_cast<int64_t>(std::time(nullptr)));
  }
  WriteRegistryWideString(L"WebDavLastStatus", msg);
}

}  // namespace

WebDavSettings LoadWebDavSettings() {
  WebDavSettings s;
  s.enabled = IsWeaselWebDavEnabled();
  s.url = NormalizeBaseUrl(ReadRegistryWideString(L"WebDavUrl"));
  s.username = TrimWide(ReadRegistryWideString(L"WebDavUser"));
  s.password =
      UnprotectPasswordFromBase64(ReadRegistryWideString(L"WebDavPassword"));
  s.interval_hours = GetWeaselWebDavIntervalHours();
  s.last_sync_time = GetWeaselWebDavLastSyncTime();
  s.last_status = ReadRegistryWideString(L"WebDavLastStatus");
  return s;
}

bool SaveWebDavSettings(const WebDavSettings& settings) {
  const DWORD hours =
      settings.interval_hours == 0 ? 6 : settings.interval_hours;
  SetWeaselRegistryDword(L"WebDavEnabled", settings.enabled ? 1 : 0);
  SetWeaselRegistryDword(L"WebDavIntervalHours", hours);
  bool ok =
      WriteRegistryWideString(L"WebDavUrl", NormalizeBaseUrl(settings.url));
  ok &= WriteRegistryWideString(L"WebDavUser", TrimWide(settings.username));
  ok &= WriteRegistryWideString(L"WebDavPassword",
                                ProtectPasswordToBase64(settings.password));
  return ok;
}

SharedSyncAction DecideSharedConfigSync(bool has_local,
                                        bool local_empty,
                                        const std::string& local_hash,
                                        double local_mtime,
                                        bool has_remote,
                                        uint64_t remote_size,
                                        const std::string& remote_hash,
                                        double remote_updated_at,
                                        const std::string& base_hash) {
  if (has_local && has_remote && local_hash == remote_hash) {
    return SharedSyncAction::Skip;
  }
  if (has_local && !has_remote) {
    return local_empty ? SharedSyncAction::Skip : SharedSyncAction::Push;
  }
  if (!has_local && has_remote) {
    return SharedSyncAction::Pull;
  }
  if (!(has_local && has_remote)) {
    return SharedSyncAction::Skip;
  }

  const bool has_base = !base_hash.empty();
  if (has_base) {
    const bool local_changed = (local_hash != base_hash);
    const bool remote_changed = (remote_hash != base_hash);
    if (remote_changed && !local_changed) {
      return SharedSyncAction::Pull;
    }
    if (local_changed && !remote_changed) {
      return SharedSyncAction::Push;
    }
  } else {
    // On first sync (no baseline), never overwrite real remote/local configs
    // with a 0-byte Configurator placeholder created during fresh install.
    if (local_empty && remote_size > 0) {
      return SharedSyncAction::Pull;
    }
    if (!local_empty && remote_size == 0) {
      return SharedSyncAction::Push;
    }
  }

  if (local_empty && remote_size > 0) {
    return SharedSyncAction::Pull;
  }
  return (remote_updated_at >= local_mtime - 2.0) ? SharedSyncAction::Pull
                                                  : SharedSyncAction::Push;
}

std::wstring FormatUnixTimestampLocal(int64_t unix_seconds) {
  if (unix_seconds <= 0)
    return L"-";
  const std::time_t t = static_cast<std::time_t>(unix_seconds);
  std::tm tm_local{};
  if (localtime_s(&tm_local, &t) != 0)
    return L"-";
  wchar_t buf[32] = {0};
  wcsftime(buf, _countof(buf), L"%Y-%m-%d %H:%M:%S", &tm_local);
  return buf;
}

WebDavSyncResult RunWebDavSync(Configurator& configurator) {
  WebDavSyncResult result;
  const WebDavSettings cfg = LoadWebDavSettings();
  const ParsedBaseUrl parsed = ParseBaseUrl(cfg.url);
  if (!parsed.valid) {
    result.message = L"WebDAV URL invalid or empty.";
    SaveLastSyncStatus(false, result.message);
    return result;
  }

  WebDavHttpClient client(parsed, cfg.username, cfg.password);
  if (!client.Ready()) {
    result.message = L"Failed to initialize WinHTTP client.";
    SaveLastSyncStatus(false, result.message);
    return result;
  }

  const fs::path user_dir = WeaselUserDataPath();
  const fs::path sync_dir = user_dir / L"sync";
  const fs::path state_file = sync_dir / L".shared_config_state.json";
  const fs::path backup_dir = sync_dir / L".config_backups";
  std::error_code ec;
  fs::create_directories(sync_dir, ec);

  const std::string my_id = ReadInstallationId(user_dir);
  LOG(INFO) << "WebDAV sync started for device: " << my_id;

  // Step 0: Sync shared_config/
  std::map<std::string, RemoteEntry> remote_manifest;
  HttpResponse mf_resp = client.Request(L"GET", kSharedManifestRel);
  if (mf_resp.status == 200) {
    if (!ParseManifestJson(mf_resp.body, remote_manifest)) {
      result.message = L"Invalid shared_config/manifest.json on server.";
      SaveLastSyncStatus(false, result.message);
      return result;
    }
  } else if (mf_resp.status != 404) {
    result.message = L"Failed to fetch manifest.json (HTTP " +
                     std::to_wstring(mf_resp.status) + L").";
    SaveLastSyncStatus(false, result.message);
    return result;
  }

  std::map<std::string, std::string> base_hashes;
  LoadLocalStateJson(state_file, base_hashes);

  const std::vector<std::string> local_rels =
      CollectSharedConfigFiles(user_dir);
  std::set<std::string> all_rels(local_rels.begin(), local_rels.end());
  for (const auto& kv : remote_manifest) {
    all_rels.insert(kv.first);
  }

  bool need_deploy = false;
  bool manifest_dirty = false;
  bool state_dirty = false;

  for (const std::string& rel : all_rels) {
    const fs::path local_path = user_dir / u8tow(rel);
    std::string local_bytes;
    const bool has_local = fs::is_regular_file(local_path, ec) &&
                           ReadFileBytes(local_path, local_bytes);
    const std::string local_hash = has_local ? Sha256Hex(local_bytes) : "";

    auto rem_it = remote_manifest.find(rel);
    const bool has_remote = (rem_it != remote_manifest.end());
    const std::string remote_hash = has_remote ? rem_it->second.sha256 : "";

    auto base_it = base_hashes.find(rel);
    const bool has_base = (base_it != base_hashes.end());
    const std::string base_hash = has_base ? base_it->second : "";

    const std::string remote_rel = std::string(kSharedConfigPrefix) + "/" + rel;
    const double local_mtime =
        has_local ? GetFileMtimeUnixSeconds(local_path) : 0.0;
    const uint64_t remote_size = has_remote ? rem_it->second.size : 0;
    const double remote_updated_at =
        has_remote ? rem_it->second.updated_at : 0.0;

    if (has_local && has_remote && local_hash == remote_hash) {
      if (!has_base || base_hash != local_hash) {
        base_hashes[rel] = local_hash;
        state_dirty = true;
      }
      continue;
    }

    const SharedSyncAction action = DecideSharedConfigSync(
        has_local, local_bytes.empty(), local_hash, local_mtime, has_remote,
        remote_size, remote_hash, remote_updated_at, base_hash);
    const bool pull_remote = (action == SharedSyncAction::Pull);
    const bool push_local = (action == SharedSyncAction::Push);

    if (pull_remote) {
      if (has_local)
        BackupLocalConfig(user_dir, backup_dir, rel);
      HttpResponse dl = client.Request(L"GET", remote_rel);
      if (dl.status == 200 && WriteFileAtomic(local_path, dl.body)) {
        base_hashes[rel] = Sha256Hex(dl.body);
        state_dirty = true;
        need_deploy = true;
        ++result.shared_downloaded;
        Sleep(120);
      }
    } else if (push_local) {
      if (client.UploadBytes(remote_rel, local_bytes)) {
        RemoteEntry entry;
        entry.sha256 = local_hash;
        entry.size = local_bytes.size();
        entry.updated_at = GetFileMtimeUnixSeconds(local_path);
        entry.updated_by = my_id;
        remote_manifest[rel] = std::move(entry);
        base_hashes[rel] = local_hash;
        manifest_dirty = true;
        state_dirty = true;
        ++result.shared_uploaded;
      }
    }
  }

  bool manifest_ok = true;
  if (manifest_dirty) {
    const std::string mf_json = SerializeManifestJson(remote_manifest);
    if (!client.UploadBytes(kSharedManifestRel, mf_json)) {
      manifest_ok = false;
      LOG(WARNING) << "Failed to upload shared_config/manifest.json";
    }
  }
  if (manifest_ok && state_dirty) {
    WriteFileAtomic(state_file, SerializeLocalStateJson(base_hashes));
  }

  if (need_deploy) {
    result.deployed = (configurator.UpdateWorkspace(false) == 0);
  }

  // Step 1: Pull remote device userdb files (excluding shared_config/ & root)
  using weasel_webdav::SnapshotResult;
  const auto dictionary_failure = [&](const wchar_t* message) {
    result.message = message;
    SaveLastSyncStatus(false, result.message);
    return result;
  };
  const auto fetch_snapshot =
      [&](const std::string& rel) -> std::optional<std::string> {
    HttpResponse response = client.Request(L"GET", rel);
    if (response.status != 200 || !response.body_complete)
      return std::nullopt;
    return std::move(response.body);
  };

  client.EnsureDir("");
  std::map<std::string, std::optional<uint64_t>> remote_userdb;
  if (!client.ListRemoteFiles({kSharedConfigPrefix}, remote_userdb))
    return dictionary_failure(L"Failed to list remote WebDAV directories.");

  const std::string my_prefix = my_id + "/";
  for (const auto& kv : remote_userdb) {
    const std::string& rel = kv.first;
    if (rel.find('/') == std::string::npos)
      continue;
    const fs::path local_file = sync_dir / u8tow(rel);
    const bool local_exists = fs::exists(local_file, ec);
    if (ec)
      return dictionary_failure(
          L"Failed to inspect local dictionary snapshot.");
    const auto pull = weasel_webdav::PullSnapshot(
        rel.compare(0, my_prefix.size(), my_prefix) == 0, local_exists,
        [&](std::string& bytes) { return ReadFileBytes(local_file, bytes); },
        [&] { return fetch_snapshot(rel); },
        [&](const std::string& bytes) {
          return WriteFileAtomic(local_file, bytes);
        });
    if (pull == SnapshotResult::Failed)
      return dictionary_failure(
          L"Failed to refresh WebDAV dictionary snapshot.");
    if (pull == SnapshotResult::Transferred)
      ++result.userdb_downloaded;
  }

  // Step 2: Merge and export local Rime user data. Do not merge stale or
  // incomplete peer data after a failed download.
  if (configurator.SyncUserData(false) != 0)
    return dictionary_failure(L"Rime user data sync failed.");

  // Step 3: Upload this device's changed sync files.
  const fs::path my_sync_dir = sync_dir / u8tow(my_id);
  const bool has_export = fs::exists(my_sync_dir, ec);
  if (ec)
    return dictionary_failure(L"Failed to inspect exported dictionary files.");
  if (has_export) {
    fs::recursive_directory_iterator it(my_sync_dir, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      const bool is_file = it->is_regular_file(ec);
      if (ec)
        break;
      if (!is_file)
        continue;
      const fs::path rel_path = fs::relative(it->path(), sync_dir, ec);
      if (ec || rel_path.empty())
        return dictionary_failure(
            L"Failed to resolve dictionary snapshot path.");
      const std::string rel = wtou8(rel_path.generic_wstring());
      std::string bytes;
      if (!ReadFileBytes(it->path(), bytes))
        return dictionary_failure(
            L"Failed to read exported dictionary snapshot.");
      auto remote = remote_userdb.find(rel);
      const bool remote_exists = remote != remote_userdb.end();
      const auto push = weasel_webdav::PushSnapshot(
          bytes, remote_exists, remote_exists ? remote->second : std::nullopt,
          [&] { return fetch_snapshot(rel); },
          [&](const std::string& data) {
            return client.UploadBytes(rel, data);
          });
      if (push == SnapshotResult::Failed)
        return dictionary_failure(
            L"Failed to verify or upload WebDAV dictionary snapshot.");
      if (push == SnapshotResult::Transferred)
        ++result.userdb_uploaded;
    }
    if (ec)
      return dictionary_failure(
          L"Failed to enumerate exported dictionary files.");
  }

  result.ok = true;
  const int64_t now = static_cast<int64_t>(std::time(nullptr));
  std::wostringstream summary;
  summary << FormatUnixTimestampLocal(now) << L" OK (config +"
          << result.shared_uploaded << L"/-" << result.shared_downloaded
          << L", userdb +" << result.userdb_uploaded << L"/-"
          << result.userdb_downloaded << L")";
  result.message = summary.str();
  SaveLastSyncStatus(true, result.message);
  LOG(INFO) << "WebDAV sync completed: " << wtou8(result.message);
  return result;
}

namespace {

bool ParseAutoPairRulesJson(const std::string& body,
                            int& version_out,
                            size_t& excluded_out,
                            size_t& pairs_out) {
  version_out = 0;
  excluded_out = 0;
  pairs_out = 0;
  try {
    std::istringstream iss(body);
    boost::property_tree::ptree pt;
    boost::property_tree::read_json(iss, pt);
    const std::string ver_str = pt.get<std::string>("version", "0");
    try {
      version_out = std::stoi(ver_str);
    } catch (...) {
      version_out = 0;
    }
    auto ex_opt = pt.get_child_optional("excluded_apps");
    auto pairs_opt = pt.get_child_optional("pairs");
    if (!ex_opt && !pairs_opt)
      return false;
    if (ex_opt) {
      for (const auto& item : *ex_opt) {
        if (!TrimAscii(item.second.get_value<std::string>("")).empty()) {
          ++excluded_out;
        }
      }
    }
    if (pairs_opt) {
      for (const auto& item : *pairs_opt) {
        size_t cnt = 0;
        for (const auto& child : item.second) {
          if (!child.second.get_value<std::string>("").empty())
            ++cnt;
        }
        if (cnt == 2)
          ++pairs_out;
      }
    }
    return excluded_out > 0 || pairs_out > 0;
  } catch (const std::exception&) {
    return false;
  }
}

void SaveRulesSyncStatus(bool ok, const std::wstring& msg) {
  if (ok) {
    SetWeaselRegistryQword(L"AutoPairRulesLastSyncTime",
                           static_cast<int64_t>(std::time(nullptr)));
  }
  WriteRegistryWideString(L"AutoPairRulesLastStatus", msg);
}

}  // namespace

AutoPairRulesSettings LoadAutoPairRulesSettings() {
  AutoPairRulesSettings s;
  s.enabled = IsWeaselAutoPairRulesSyncEnabled();
  s.last_sync_time = GetWeaselAutoPairRulesLastSyncTime();
  s.last_status = ReadRegistryWideString(L"AutoPairRulesLastStatus");

  std::error_code ec;
  fs::path active = WeaselUserDataPath() / L"autopair_rules.json";
  if (!fs::is_regular_file(active, ec)) {
    active = WeaselSharedDataPath() / L"autopair_rules.json";
  }
  std::string body;
  if (fs::is_regular_file(active, ec) && ReadFileBytes(active, body)) {
    int ver = 0;
    size_t ex = 0, pr = 0;
    if (ParseAutoPairRulesJson(body, ver, ex, pr)) {
      s.rules_version = ver;
    }
  }
  return s;
}

void SaveAutoPairRulesSyncEnabled(bool enabled) {
  SetWeaselAutoPairRulesSyncEnabled(enabled);
}

AutoPairRulesSyncResult RunAutoPairRulesSync() {
  AutoPairRulesSyncResult res;
  const ParsedBaseUrl parsed = ParseBaseUrl(kAutoPairRulesFeedUrl);
  // Note: ParseBaseUrl appends '/'; strip it back to request the exact JSON
  // path
  ParsedBaseUrl file_base = parsed;
  if (file_base.base_path.size() > 1 && file_base.base_path.back() == L'/') {
    file_base.base_path.pop_back();
  }
  if (!file_base.valid) {
    res.message = L"Invalid rules feed URL.";
    SaveRulesSyncStatus(false, res.message);
    return res;
  }

  WebDavHttpClient client(file_base, L"", L"");
  if (!client.Ready()) {
    res.message = L"WinHTTP init failed.";
    SaveRulesSyncStatus(false, res.message);
    return res;
  }

  const HttpResponse resp = client.Request(L"GET", "", "", L"", 1);
  if (resp.status != 200 || resp.body.empty()) {
    res.message =
        L"GitHub fetch failed (HTTP " + std::to_wstring(resp.status) + L")";
    SaveRulesSyncStatus(false, res.message);
    return res;
  }

  if (!ParseAutoPairRulesJson(resp.body, res.version, res.excluded_count,
                              res.pairs_count)) {
    res.message = L"Invalid autopair_rules.json payload.";
    SaveRulesSyncStatus(false, res.message);
    return res;
  }

  const fs::path dst = WeaselUserDataPath() / L"autopair_rules.json";
  if (!WriteFileAtomic(dst, resp.body)) {
    res.message = L"Failed to save autopair_rules.json locally.";
    SaveRulesSyncStatus(false, res.message);
    return res;
  }

  res.ok = true;
  const int64_t now = static_cast<int64_t>(std::time(nullptr));
  std::wostringstream oss;
  oss << FormatUnixTimestampLocal(now) << L" OK (v" << res.version << L", apps="
      << res.excluded_count << L", pairs=" << res.pairs_count << L")";
  res.message = oss.str();
  SaveRulesSyncStatus(true, res.message);
  LOG(INFO) << "Auto-pair rules synced: " << wtou8(res.message);
  return res;
}
