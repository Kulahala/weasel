#include <WeaselUpdateToast.h>
#include <WeaselUpdateToastIdentityCommand.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

namespace {

using namespace weasel::update_toast;

void Require(bool ok, const char* message) {
  if (!ok) {
    std::cerr << message << '\n';
    std::exit(1);
  }
}

std::string Utf8(const std::wstring& wide) {
  Require(wide.size() <=
              static_cast<std::size_t>(std::numeric_limits<int>::max()),
          "oversized XML");
  const int input_size = static_cast<int>(wide.size());
  const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                        wide.data(), input_size, nullptr, 0,
                                        nullptr, nullptr);
  Require(bytes > 0, "cannot size UTF-8 XML");
  std::string result(static_cast<std::size_t>(bytes), '\0');
  Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
                              input_size, result.data(), bytes, nullptr,
                              nullptr) == bytes,
          "cannot encode UTF-8 XML");
  return result;
}

void WriteFixture(const char* path, CheckResult result) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << Utf8(BuildUpdateToastXml(result));
  file.close();
  Require(file.good(), "cannot write XML fixture");
}

}  // namespace

int main() {
  static_assert(
      PlanNotice(CheckOrigin::kAutomatic, CheckResult::kUpdateAvailable)
          .submit);
  static_assert(
      !PlanNotice(CheckOrigin::kAutomatic, CheckResult::kUpdateAvailable)
           .retain_manual_status);
  static_assert(
      !PlanNotice(CheckOrigin::kAutomatic, CheckResult::kUpToDate).submit);
  static_assert(!PlanNotice(CheckOrigin::kAutomatic, CheckResult::kFailed)
                     .submit);

  for (CheckResult result : {CheckResult::kUpdateAvailable,
                             CheckResult::kUpToDate, CheckResult::kFailed}) {
    const auto plan = PlanNotice(CheckOrigin::kManual, result);
    Require(plan.submit && plan.retain_manual_status,
            "manual checks must remain discoverable");
    Require(SubmitUpdateToast(CheckOrigin::kManual, result, false) ==
                Delivery::kUnavailable,
            "unregistered adapter must not call the WinRT platform");
  }

  Require(SubmitUpdateToast(CheckOrigin::kAutomatic, CheckResult::kUpToDate,
                            true) == Delivery::kSkipped &&
              SubmitUpdateToast(CheckOrigin::kAutomatic, CheckResult::kFailed,
                                true) == Delivery::kSkipped,
          "silent automatic outcomes must not initialize the toast platform");

  Require(IsUpdateToastIdentityCommand(L"-Embedding") &&
              IsUpdateToastIdentityCommand(L"/verify-update-toast") &&
              !IsUpdateToastIdentityCommand(L"/update") &&
              !IsUpdateToastIdentityCommand(L"/register-update-toast C:\\tmp") &&
              !IsUpdateToastIdentityCommand(L"/view-update-toast https://example.com"),
          "only exact helper commands may dispatch");
  using namespace weasel::update_toast::sender;
  Require(IsExpectedActivation(kAppId, kActivation, 0),
          "known typed activation must be accepted");
  Require(!IsExpectedActivation(nullptr, kActivation, 0) &&
              !IsExpectedActivation(kAppId, nullptr, 0) &&
              !IsExpectedActivation(L"Foreign.Application", kActivation, 0) &&
              !IsExpectedActivation(kAppId, kShortcutCommand, 0) &&
              !IsExpectedActivation(kAppId, kReleasePage, 0) &&
              !IsExpectedActivation(kAppId, L"view-update-v1 /update", 0) &&
              !IsExpectedActivation(kAppId, kActivation, 1),
          "only the exact activation token with no input may be accepted");

  WriteFixture("available.xml", CheckResult::kUpdateAvailable);
  WriteFixture("latest.xml", CheckResult::kUpToDate);
  WriteFixture("failed.xml", CheckResult::kFailed);
}
