#pragma once

namespace weasel::public_dictionary {

struct ManualPlan {
  bool migrate;
  bool download;
  constexpr bool NeedsUpdate() const { return migrate || download; }
};

constexpr ManualPlan PlanManualUpdate(bool upstream_differs,
                                      bool has_shadows,
                                      bool has_stale_shadows) {
  return {has_stale_shadows || (upstream_differs && has_shadows),
          upstream_differs};
}

enum class ManualResult { kLatest, kCancelled, kFailed, kUpdated };

// Called only after metadata and the exact public-shadow plan are verified.
// One consent covers both operations, and failure never advances to download.
template <class Confirm, class Migrate, class Activate>
ManualResult ExecuteManualUpdate(ManualPlan plan,
                                 Confirm confirm,
                                 Migrate migrate,
                                 Activate activate) {
  if (!plan.NeedsUpdate())
    return ManualResult::kLatest;
  if (!confirm(plan))
    return ManualResult::kCancelled;
  if (plan.migrate && !migrate())
    return ManualResult::kFailed;
  // Re-check effective generation after migration: it may expose a previously
  // installed, valid generation. Activate only if it differs from the snapshot.
  if (!activate())
    return ManualResult::kFailed;
  return ManualResult::kUpdated;
}

}  // namespace weasel::public_dictionary
