#include <WeaselLanguageBarUpdateStatus.h>

using namespace weasel::update_status;
static_assert(Decode(0, 500) == State::kNotChecked);
static_assert(Decode(Encode(State::kChecking, 123), 124) == State::kChecking);
static_assert(Decode(Encode(State::kChecking, 123), 123 + kCheckingTimeoutMs) ==
              State::kError);
static_assert(Decode(Encode(State::kAvailable, 123), 124) == State::kAvailable);
static_assert(Decode(Encode(State::kLatest, 123), 124) == State::kLatest);
static_assert(Decode(Encode(State::kError, 123), 124) == State::kError);
static_assert(Decode(Encode(State::kAvailable, 123), 123 + kResultLifetimeMs) ==
              State::kNotChecked);
static_assert(Decode(Encode(State::kLatest, 123), 122) == State::kNotChecked);
static_assert(Decode(250, 123) == State::kNotChecked);
static_assert(SelectBadge(State::kLatest, State::kLatest) == Badge::kNone);
static_assert(SelectBadge(State::kAvailable, State::kLatest) ==
              Badge::kProgram);
static_assert(SelectBadge(State::kLatest, State::kAvailable) ==
              Badge::kDictionary);
static_assert(SelectBadge(State::kAvailable, State::kAvailable) ==
              Badge::kProgram);
int main() {
  return Label(State::kChecking,
               MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)) &&
                 Label(State::kAvailable,
                       MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)) &&
                 Label(State::kError,
                       MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL)) &&
                 !Label(State::kNotChecked,
                        MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US))
             ? 0
             : 1;
}
