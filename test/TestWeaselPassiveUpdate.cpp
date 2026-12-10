#include <winsock2.h>
#include <WeaselPassiveUpdate.h>
#include <winsparkle.h>

#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

namespace {

using weasel_update::PassiveOrigin;
using weasel_update::PassiveOutcome;

void Require(bool ok, const char* reason) {
  if (!ok) {
    std::cerr << reason << '\n';
    std::exit(1);
  }
}

// One local response per test, with no real update server or download.
class LoopbackFeed {
 public:
  explicit LoopbackFeed(const std::string& version) {
    listener_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Require(listener_ != INVALID_SOCKET, "Cannot create local fixture socket");
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    Require(::bind(listener_, reinterpret_cast<sockaddr*>(&address), size) == 0,
            "Cannot bind to loopback");
    Require(::getsockname(listener_, reinterpret_cast<sockaddr*>(&address),
                          &size) == 0,
            "Cannot get the fixture port");
    Require(::listen(listener_, 1) == 0, "Cannot listen");
    const auto base =
        "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port));
    url = base + "/feed.xml";
    std::string body = "<broken";
    if (!version.empty()) {
      body =
          "<rss version=\"2.0\" xmlns:sparkle="
          "\"http://www.andymatuschak.org/xml-namespaces/sparkle\">"
          "<channel><item><title>Fixture</title>"
          "<enclosure url=\"" +
          base +
          "/blocked-installer.exe\" "
          "sparkle:version=\"" +
          version +
          "\" "
          "type=\"application/octet-stream\"/>"
          "</item></channel></rss>";
    }
    const auto response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/rss+xml\r\n"
        "Connection: close\r\n"
        "Content-Length: " +
        std::to_string(body.size()) + "\r\n\r\n" + body;
    // Send only the feed. Nothing listens outside loopback or serves a payload.
    worker_ = std::thread([listener = listener_, response] {
      const auto client = ::accept(listener, nullptr, nullptr);
      if (client == INVALID_SOCKET)
        return;
      const DWORD timeout = 5000;
      ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeout), sizeof(timeout));
      char buffer[4096];
      if (::recv(client, buffer, sizeof(buffer), 0) > 0) {
        size_t sent = 0;
        while (sent < response.size()) {
          const auto count =
              ::send(client, response.data() + sent,
                     static_cast<int>(response.size() - sent), 0);
          if (count <= 0)
            break;
          sent += static_cast<size_t>(count);
        }
        ::shutdown(client, SD_SEND);
      }
      ::closesocket(client);
    });
  }

  ~LoopbackFeed() {
    ::closesocket(listener_);
    worker_.join();
  }

  std::string url;

 private:
  SOCKET listener_ = INVALID_SOCKET;
  std::thread worker_;
};

std::mutex result_mutex;
HANDLE arrived = nullptr;
PassiveOutcome outcome = PassiveOutcome::Error;
PassiveOrigin origin = PassiveOrigin::Manual;
std::string found_version;

void __cdecl OnResult(PassiveOutcome result,
                      PassiveOrigin check,
                      const char* version) {
  const std::lock_guard<std::mutex> lock(result_mutex);
  outcome = result;
  origin = check;
  found_version = version ? version : "";
  ::SetEvent(arrived);
}

BOOL CALLBACK CheckWindow(HWND window, LPARAM visible_result) {
  DWORD process = 0;
  ::GetWindowThreadProcessId(window, &process);
  if (process == ::GetCurrentProcessId() && ::IsWindowVisible(window)) {
    *reinterpret_cast<bool*>(visible_result) = true;
    return FALSE;
  }
  return TRUE;
}

void RequireNoVisibleWindow() {
  bool visible = false;
  ::EnumWindows(CheckWindow, reinterpret_cast<LPARAM>(&visible));
  Require(!visible, "Passive check displayed a legacy updater window");
}

void CheckResult(PassiveOutcome expected,
                 PassiveOrigin expected_origin,
                 const std::string& version) {
  Require(::WaitForSingleObject(arrived, 10000) == WAIT_OBJECT_0,
          "Passive result did not arrive");
  const std::lock_guard<std::mutex> lock(result_mutex);
  Require(outcome == expected && origin == expected_origin &&
              found_version == version,
          "Result kind, check origin or borrowed version was wrong");
  RequireNoVisibleWindow();
}

void SetTestValue(const std::string& path, const char* key, const char* value) {
  HKEY key_handle = nullptr;
  Require(::RegCreateKeyExA(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &key_handle,
                            nullptr) == ERROR_SUCCESS,
          "Cannot create temporary fixture settings");
  const auto size =
      static_cast<DWORD>(std::char_traits<char>::length(value) + 1);
  const auto status = ::RegSetValueExA(
      key_handle, key, 0, REG_SZ, reinterpret_cast<const BYTE*>(value), size);
  ::RegCloseKey(key_handle);
  Require(status == ERROR_SUCCESS,
          "Cannot configure temporary fixture setting");
}

}  // namespace

int main(int argc, char* argv[]) {
  WSADATA winsock = {};
  Require(::WSAStartup(MAKEWORD(2, 2), &winsock) == 0,
          "Cannot initialize loopback networking");
  const auto module = ::GetModuleHandleW(L"WinSparkle.dll");
  const auto setter = weasel_update::ResolvePassiveResultCallbackSetter(module);
  const auto start = weasel_update::ResolvePassiveCheckStarter(module);
  Require(setter && start, "Missing private passive API exports");
  Require(start() == 0, "Unregistered starter should fail immediately");
  arrived = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  Require(arrived != nullptr, "Cannot create fixture event");
  setter(OnResult);

  const auto path = "Software\\Rime\\Weasel\\PassiveSmoke-" +
                    std::to_string(::GetCurrentProcessId());
  win_sparkle_set_registry_path(path.c_str());
  win_sparkle_set_app_details(L"Rime", L"Weasel test", L"1.0");
  win_sparkle_set_app_build_version(L"1.0");
  if (argc == 2 && std::string(argv[1]) == "periodic") {
    LoopbackFeed feed("9.0");
    win_sparkle_set_appcast_url(feed.url.c_str());
    win_sparkle_set_automatic_check_for_updates(1);
    win_sparkle_init();
    CheckResult(PassiveOutcome::Available, PassiveOrigin::Periodic, "9.0");
    Require(win_sparkle_get_automatic_check_for_updates() == 1,
            "Periodic mode changed the user's opt-in");
  } else {
    // Mimic a second startup with no explicit choice. The hooked host should
    // neither open the permission dialog nor write any consent.
    SetTestValue(path, "DidRunOnce", "1");
    win_sparkle_init();
    char consent[8] = {};
    DWORD consent_size = sizeof(consent);
    Require(::RegGetValueA(HKEY_CURRENT_USER, path.c_str(), "CheckForUpdates",
                           RRF_RT_REG_SZ, nullptr, consent,
                           &consent_size) == ERROR_FILE_NOT_FOUND,
            "Unset update consent should remain unset");
    RequireNoVisibleWindow();
    win_sparkle_set_automatic_check_for_updates(0);
    SetTestValue(path, "SkipThisVersion", "9.0");
    const auto check = [&](const std::string& feed_version,
                           PassiveOutcome expected,
                           const std::string& displayed_version) {
      LoopbackFeed feed(feed_version);
      ::ResetEvent(arrived);
      win_sparkle_set_appcast_url(feed.url.c_str());
      Require(start() == 1, "Private manual check did not start");
      CheckResult(expected, PassiveOrigin::Manual, displayed_version);
    };
    check("9.0", PassiveOutcome::Available, "9.0");
    check("1.0", PassiveOutcome::Latest, "");
    check("", PassiveOutcome::Error, "");
    Require(win_sparkle_get_automatic_check_for_updates() == 0,
            "Manual check changed the user's opt-out");
  }

  win_sparkle_cleanup();
  setter(nullptr);
  ::CloseHandle(arrived);
  ::RegDeleteTreeA(HKEY_CURRENT_USER, path.c_str());
  ::WSACleanup();
  std::cout << "Passive WinSparkle update results passed.\n";
}
