// Standalone regression: c++ -std=c++17 test/TestWebDavSnapshotSync.cpp -o
// /tmp/test-weasel-sync
#include "../WeaselDeployer/WebDavSnapshotSync.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <utility>

namespace {

using weasel_webdav::PullSnapshot;
using weasel_webdav::PushSnapshot;
using weasel_webdav::SnapshotResult;

void Check(bool condition, const char* description) {
  if (!condition) {
    std::cerr << description << '\n';
    std::exit(1);
  }
}

struct Fixture {
  std::optional<std::string> local;
  std::optional<std::string> remote;
  bool fail_get = false;
  bool fail_put = false;
  bool fail_write = false;
  int gets = 0;
  int puts = 0;
  int writes = 0;

  Fixture(std::optional<std::string> local, std::optional<std::string> remote)
      : local(std::move(local)), remote(std::move(remote)) {}

  std::optional<std::string> Get() {
    ++gets;
    return fail_get ? std::nullopt : remote;
  }

  SnapshotResult Push(std::optional<std::uint64_t> listed_size) {
    return PushSnapshot(
        local.value(), remote.has_value(), listed_size, [&] { return Get(); },
        [&](const std::string& bytes) {
          ++puts;
          if (fail_put)
            return false;
          remote = bytes;
          return true;
        });
  }

  SnapshotResult Pull(bool own = false) {
    return PullSnapshot(
        own, local.has_value(),
        [&](std::string& bytes) {
          if (!local)
            return false;
          bytes = *local;
          return true;
        },
        [&] { return Get(); },
        [&](const std::string& bytes) {
          ++writes;
          if (fail_write)
            return false;
          local = bytes;
          return true;
        });
  }
};

}  // namespace

int main() {
  const std::string old_row = u8"詞條\tci tiao\tc=7 d=0.5 t=11\n";
  const std::string new_row = u8"詞條\tci tiao\tc=8 d=0.6 t=12\n";
  Check(old_row.size() == new_row.size() && old_row != new_row,
        "Fixture must differ in contents but have equal byte counts");

  Fixture writer(new_row, old_row);
  Check(writer.Push(old_row.size()) == SnapshotResult::Transferred &&
            writer.gets == 1 && writer.puts == 1 && writer.remote == new_row,
        "Device A must publish an equal-size edit");

  Fixture reader(old_row, writer.remote);
  Check(reader.Pull() == SnapshotResult::Transferred && reader.gets == 1 &&
            reader.writes == 1 && reader.local == new_row,
        "Device B must refresh an equal-size cached peer snapshot");

  Check(writer.Push(new_row.size()) == SnapshotResult::Unchanged &&
            reader.Pull() == SnapshotResult::Unchanged && writer.gets == 2 &&
            reader.gets == 2 && writer.puts == 1 && reader.writes == 1,
        "An unchanged snapshot must neither PUT nor rewrite the local file");

  Fixture own(old_row, new_row);
  Check(own.Pull(true) == SnapshotResult::Unchanged && own.gets == 0 &&
            own.local == old_row,
        "An existing own snapshot is not overwritten by a remote copy");

  Fixture restore(std::nullopt, new_row);
  Check(restore.Pull(true) == SnapshotResult::Transferred &&
            restore.local == new_row,
        "A missing own snapshot is restored before merge");

  Fixture first(new_row, std::nullopt);
  Check(first.Push(std::nullopt) == SnapshotResult::Transferred &&
            first.gets == 0 && first.puts == 1,
        "An unlisted snapshot uploads without a comparison GET");

  Fixture resized(new_row + "extra\n", old_row);
  Check(resized.Push(old_row.size()) == SnapshotResult::Transferred &&
            resized.gets == 0 && resized.puts == 1,
        "A known size difference needs no comparison GET");

  Fixture unknown(new_row, old_row);
  Check(unknown.Push(std::nullopt) == SnapshotResult::Transferred &&
            unknown.gets == 1 && unknown.puts == 1,
        "Lack of a size property must fall back to byte comparison");

  Fixture unavailable(new_row, old_row);
  unavailable.fail_get = true;
  Check(unavailable.Push(old_row.size()) == SnapshotResult::Failed &&
            unavailable.puts == 0 && unavailable.remote == old_row &&
            unavailable.Pull() == SnapshotResult::Failed &&
            unavailable.writes == 0 && unavailable.local == new_row,
        "A failed or incomplete GET must not overwrite either copy");

  Fixture broken(new_row, old_row);
  broken.fail_put = true;
  broken.fail_write = true;
  Check(broken.Push(old_row.size()) == SnapshotResult::Failed &&
            broken.Pull() == SnapshotResult::Failed,
        "A failed PUT or local replacement must propagate as failure");
  std::cout << "WebDAV dictionary snapshot regression passed.\n";
}
