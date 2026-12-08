#pragma once

#include "holonight_packages_build/git_commands.h"
#include "holonight_packages_build/process_runner.h"
#include "holonight_packages_build/review_listing.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_build_runner {

enum class GitError : std::uint8_t {
  NotFound,     // the repository does not exist (REQ-F-016)
  Failed,       // git failed; `detail` holds its first error line
  TimedOut,     // the 300 s timer (REQ-NF-007)
  Interrupted,  // a cancel
  TooLarge,     // a blob over the hashing cap
  BadOutput,    // output that does not parse
};

struct GitFailure {
  GitError error = GitError::Failed;
  std::string detail;  // sanitized, at most 256 bytes; never file content

  bool operator==(const GitFailure&) const = default;
};

template <typename T>
using GitResult = std::expected<T, GitFailure>;

struct BlobRead {
  std::string content;  // at most the requested limit
  bool truncated = false;
};

// aur-build-workflow DESIGN 5.3: every git step of a build, run synchronously on the build thread through the
// ProcessRunner, with the commands of git_commands.h. A cancel reaches a running step through
// ProcessRunner::interrupt().
class GitRunner {
 public:
  GitRunner(std::shared_ptr<holonight_packages_build::ProcessRunner> processes,
            holonight_packages_build::GitContext context);

  [[nodiscard]] GitResult<void> clone(std::string_view pkgbase, const std::filesystem::path& repo) const;
  // The pinned commit: HEAD of the clone (REQ-F-002). An empty repository is NotFound.
  [[nodiscard]] GitResult<std::string> pin(const std::filesystem::path& repo) const;
  [[nodiscard]] bool hasCommit(const std::filesystem::path& repo, std::string_view commit) const;
  [[nodiscard]] GitResult<std::vector<holonight_packages_build::TreeEntry>> listTree(const std::filesystem::path& repo,
                                                                                     std::string_view commit) const;
  // The first `limit` bytes of a blob, read by object id.
  [[nodiscard]] GitResult<BlobRead> readBlob(const std::filesystem::path& repo, std::string_view object,
                                             std::size_t limit) const;
  // SHA-256 of a whole blob, streamed; TooLarge above `cap` bytes.
  [[nodiscard]] GitResult<std::string> hashBlob(const std::filesystem::path& repo, std::string_view object,
                                                std::uint64_t cap) const;
  [[nodiscard]] GitResult<std::vector<holonight_packages_build::DiffEntry>> rawDiff(const std::filesystem::path& repo,
                                                                                    std::string_view baseline,
                                                                                    std::string_view commit) const;
  [[nodiscard]] GitResult<BlobRead> fileDiff(const std::filesystem::path& repo, std::string_view baseline,
                                             std::string_view commit, std::string_view path, std::size_t limit) const;
  // Checks `commit` out into `source` (no .git there).
  [[nodiscard]] GitResult<void> exportTree(const std::filesystem::path& repo, const std::filesystem::path& source,
                                           std::string_view commit) const;
  // REQ-F-018: the work tree holds exactly `commit`: HEAD equals it and status prints nothing.
  [[nodiscard]] GitResult<bool> treeMatches(const std::filesystem::path& repo, const std::filesystem::path& source,
                                            std::string_view commit) const;

  [[nodiscard]] const holonight_packages_build::GitContext& context() const { return context_; }

 private:
  [[nodiscard]] holonight_packages_build::ProcessResult run(const holonight_packages_build::GitCommand& command,
                                                            const holonight_packages_build::RunOptions& options) const;
  [[nodiscard]] holonight_packages_build::RunOptions options() const;

  std::shared_ptr<holonight_packages_build::ProcessRunner> processes_;
  holonight_packages_build::GitContext context_;
};

}  // namespace holonight_packages_build_runner
