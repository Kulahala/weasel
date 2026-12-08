#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace weasel_webdav {

enum class SnapshotResult { Unchanged, Transferred, Failed };

// A device publishes its own snapshots. Restore its own remote snapshot only
// when the local copy is missing, before asking Rime to merge and export.
template <typename ReadLocal, typename FetchRemote, typename WriteLocal>
SnapshotResult PullSnapshot(bool own_snapshot,
                            bool local_exists,
                            ReadLocal read_local,
                            FetchRemote fetch_remote,
                            WriteLocal write_local) {
  if (own_snapshot && local_exists)
    return SnapshotResult::Unchanged;
  const auto remote_bytes = fetch_remote();
  if (!remote_bytes)
    return SnapshotResult::Failed;
  if (local_exists) {
    std::string local_bytes;
    if (read_local(local_bytes) && local_bytes == *remote_bytes)
      return SnapshotResult::Unchanged;
  }
  return write_local(*remote_bytes) ? SnapshotResult::Transferred
                                    : SnapshotResult::Failed;
}

// A different known size proves the content changed. Equal or missing size
// proves nothing: compare bytes before sending a PUT.
template <typename FetchRemote, typename Upload>
SnapshotResult PushSnapshot(const std::string& local_bytes,
                            bool remote_exists,
                            std::optional<std::uint64_t> remote_size,
                            FetchRemote fetch_remote,
                            Upload upload) {
  if (remote_exists && (!remote_size || *remote_size == local_bytes.size())) {
    const auto remote_bytes = fetch_remote();
    if (!remote_bytes)
      return SnapshotResult::Failed;
    if (*remote_bytes == local_bytes)
      return SnapshotResult::Unchanged;
  }
  return upload(local_bytes) ? SnapshotResult::Transferred
                             : SnapshotResult::Failed;
}

}  // namespace weasel_webdav
