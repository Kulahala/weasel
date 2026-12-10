#pragma once

#include <ctime>

namespace weasel_update {

constexpr unsigned kRetrySeconds = 3600;

// Only a due, opted-in check may query the game state. A blocked check (even
// one already in flight) uses a short retry, not the normal check interval.
template <class ShouldDefer, class Check>
unsigned AutomaticCheckDelay(bool enabled,
                             std::time_t now,
                             std::time_t last_check,
                             unsigned interval,
                             ShouldDefer should_defer,
                             Check check) {
  if (!enabled)
    return kRetrySeconds;
  const auto next_check = last_check + interval;
  if (now < next_check)
    return static_cast<unsigned>(next_check - now);
  return !should_defer() && check() ? interval : kRetrySeconds;
}

template <class ShouldDefer>
bool ShouldDeferAvailableUpdate(bool periodic,
                                bool available,
                                ShouldDefer should_defer) {
  return periodic && available && should_defer();
}

}  // namespace weasel_update
