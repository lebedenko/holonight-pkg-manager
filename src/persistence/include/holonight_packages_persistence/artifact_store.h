#pragma once

#include "holonight_packages_domain/build_types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_persistence {

struct ArtifactStoreLimits {
  std::uint64_t total_max = std::uint64_t{5} * 1024 * 1024 * 1024;  // REQ-NF-004
  std::size_t files_max = 16;
  std::chrono::seconds lifetime{std::chrono::hours(24 * 7)};  // REQ-F-043
  std::uint64_t record_file_max = std::uint64_t{256} * 1024;
};

// A read-only descriptor of a kept file; closed on destruction.
class ReadOnlyFile {
 public:
  explicit ReadOnlyFile(int descriptor) : descriptor_(descriptor) {}
  ReadOnlyFile(const ReadOnlyFile&) = delete;
  ReadOnlyFile& operator=(const ReadOnlyFile&) = delete;
  ReadOnlyFile(ReadOnlyFile&& other) noexcept : descriptor_(std::exchange(other.descriptor_, -1)) {}
  ReadOnlyFile& operator=(ReadOnlyFile&& other) noexcept;
  ~ReadOnlyFile();

  [[nodiscard]] int descriptor() const { return descriptor_; }
  // Gives the descriptor to the caller, who closes it.
  [[nodiscard]] int release() { return std::exchange(descriptor_, -1); }

 private:
  int descriptor_ = -1;
};

// What moveIn() refuses, so the engine can name the reason.
enum class MoveInError : std::uint8_t {
  StoreFull,     // the files would raise the total over total_max (artifact_store_full)
  TooManyFiles,  // more than files_max
  NotRegular,    // a link, a directory or a special file
  Failed,        // an I/O error
};

// The ready-to-install files of the build workflow (DESIGN 4.5): <dir>/<id>/<file> and <dir>/<id>/artifact.json.
// Directories are 0700 and files 0600 (REQ-NF-006). Not thread-safe: the build engine thread owns it.
class ArtifactStore {
 public:
  explicit ArtifactStore(std::filesystem::path artifacts_dir, ArtifactStoreLimits limits = {});

  // Moves `files` (regular files on the same file system) into the directory of `build`, makes them 0600 and hashes
  // them. The returned entries carry file_name, size and sha256; the caller fills in the rest from .PKGINFO. Refuses
  // before moving anything when a check fails.
  [[nodiscard]] std::expected<std::vector<holonight_packages_domain::ArtifactFile>, MoveInError> moveIn(
      const holonight_packages_domain::BuildRef& build, const std::vector<std::filesystem::path>& files);

  // Writes artifact.json atomically after checking it as load() does.
  [[nodiscard]] std::expected<void, std::string> commit(const holonight_packages_domain::ArtifactRecord& record) const;

  // The record of `build`, checked: no separator in a file name, no duplicate, at most files_max files, and each size
  // equal to the file on disk.
  [[nodiscard]] std::optional<holonight_packages_domain::ArtifactRecord> load(
      const holonight_packages_domain::BuildRef& build) const;
  // Every valid record, oldest first.
  [[nodiscard]] std::vector<holonight_packages_domain::ArtifactRecord> list() const;
  // The size on disk of every file under the store.
  [[nodiscard]] std::uint64_t totalBytes() const;

  [[nodiscard]] bool expired(const holonight_packages_domain::ArtifactRecord& record, std::int64_t now) const;

  // Deletes every artifact older than the lifetime at `now` (Unix seconds), and every directory without a valid record
  // unless its build is in `keep` (a build between moveIn and commit). Returns the deleted builds.
  std::vector<holonight_packages_domain::BuildRef> sweep(std::int64_t now,
                                                         const std::set<holonight_packages_domain::BuildRef>& keep);

  // Deletes the files and the record of `build` (REQ-F-059). False when nothing was there.
  [[nodiscard]] bool discard(const holonight_packages_domain::BuildRef& build) const;

  // Opens one kept file read-only, checking that it is a regular file of the recorded size.
  [[nodiscard]] std::expected<ReadOnlyFile, std::string> open(const holonight_packages_domain::BuildRef& build,
                                                              const std::string& file_name) const;

  [[nodiscard]] std::filesystem::path directoryOf(const holonight_packages_domain::BuildRef& build) const {
    return artifacts_dir_ / build;
  }

 private:
  std::filesystem::path artifacts_dir_;
  ArtifactStoreLimits limits_;
};

// The SHA-256 of a whole file read through `descriptor` with pread (the offset is not moved); nullopt on a read
// error.
[[nodiscard]] std::optional<std::string> fileSha256(int descriptor);

}  // namespace holonight_packages_persistence
