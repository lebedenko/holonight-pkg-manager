#include "holonight_packages_build_runner/git_runner.h"

#include "holonight_packages_build/log_buffer.h"
#include "holonight_packages_domain/build_types.h"

#include <QByteArrayView>
#include <QCryptographicHash>

#include <array>
#include <utility>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::GitCommand;
using holonight_packages_build::ProcessOutcome;
using holonight_packages_build::ProcessResult;
using holonight_packages_build::RunOptions;

constexpr std::size_t kDetailBytes = 256;

// The first non-empty stderr line, sanitized and cut.
std::string firstLine(std::string_view errors) {
  while (!errors.empty()) {
    const auto end = errors.find('\n');
    const std::string_view line = errors.substr(0, end);
    if (!line.empty()) {
      std::string clean = holonight_packages_build::sanitizeLogLine(line);
      if (clean.size() > kDetailBytes) {
        clean.resize(kDetailBytes);
      }
      return clean;
    }
    if (end == std::string_view::npos) {
      break;
    }
    errors.remove_prefix(end + 1);
  }
  return {};
}

bool saysNotFound(std::string_view errors) {
  constexpr std::array<std::string_view, 4> kPhrases{
      "not found",
      "does not appear to be a git repository",
      "does not exist",
      "Could not read from remote repository",
  };
  return std::ranges::any_of(kPhrases, [errors](std::string_view phrase) { return errors.contains(phrase); });
}

GitFailure failureOf(const ProcessResult& result) {
  switch (result.outcome) {
    case ProcessOutcome::TimedOut:
      return GitFailure{.error = GitError::TimedOut, .detail = {}};
    case ProcessOutcome::Interrupted:
      return GitFailure{.error = GitError::Interrupted, .detail = {}};
    case ProcessOutcome::OutputLimit:
      return GitFailure{.error = GitError::TooLarge, .detail = {}};
    default:
      return GitFailure{.error = GitError::Failed, .detail = firstLine(result.errors)};
  }
}

std::string trimNewline(std::string text) {
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
    text.pop_back();
  }
  return text;
}

}  // namespace

GitRunner::GitRunner(std::shared_ptr<holonight_packages_build::ProcessRunner> processes,
                     holonight_packages_build::GitContext context)
    : processes_(std::move(processes)), context_(std::move(context)) {}

RunOptions GitRunner::options() const {
  return RunOptions{
      .timeout = std::chrono::duration_cast<std::chrono::milliseconds>(context_.limits.git_timeout),
      .output_limit = std::size_t{16} * 1024 * 1024,
      .error_limit = std::size_t{64} * 1024,
      .on_output = {},
  };
}

ProcessResult GitRunner::run(const GitCommand& command, const RunOptions& options) const {
  std::error_code ignored;
  std::filesystem::create_directories(context_.home, ignored);
  return processes_->run(
      holonight_packages_build::ProcessSpec{
          .arguments = command.arguments,
          .environment = command.environment,
          .working_directory = context_.home,
          .merge_channels = false,
      },
      options);
}

GitResult<void> GitRunner::clone(std::string_view pkgbase, const std::filesystem::path& repo) const {
  const ProcessResult result = run(holonight_packages_build::cloneCommand(context_, pkgbase, repo), options());
  if (result.succeeded()) {
    return {};
  }
  GitFailure failure = failureOf(result);
  if (failure.error == GitError::Failed && saysNotFound(result.errors)) {
    failure.error = GitError::NotFound;
  }
  return std::unexpected(std::move(failure));
}

GitResult<std::string> GitRunner::pin(const std::filesystem::path& repo) const {
  const ProcessResult result = run(holonight_packages_build::pinCommand(context_, repo), options());
  if (!result.succeeded()) {
    GitFailure failure = failureOf(result);
    if (failure.error == GitError::Failed) {
      failure.error = GitError::NotFound;  // an empty repository has no HEAD commit
    }
    return std::unexpected(std::move(failure));
  }
  std::string commit = trimNewline(result.output);
  if (!holonight_packages_domain::isValidCommitId(commit)) {
    return std::unexpected(GitFailure{.error = GitError::BadOutput, .detail = {}});
  }
  return commit;
}

bool GitRunner::hasCommit(const std::filesystem::path& repo, std::string_view commit) const {
  return holonight_packages_domain::isValidCommitId(commit) &&
         run(holonight_packages_build::baselineCommand(context_, repo, commit), options()).succeeded();
}

GitResult<std::vector<holonight_packages_build::TreeEntry>> GitRunner::listTree(const std::filesystem::path& repo,
                                                                                std::string_view commit) const {
  const ProcessResult result = run(holonight_packages_build::lsTreeCommand(context_, repo, commit), options());
  if (!result.succeeded()) {
    return std::unexpected(failureOf(result));
  }
  auto entries = holonight_packages_build::parseLsTree(result.output);
  if (!entries) {
    return std::unexpected(GitFailure{.error = GitError::BadOutput, .detail = {}});
  }
  return std::move(*entries);
}

GitResult<BlobRead> GitRunner::readBlob(const std::filesystem::path& repo, std::string_view object,
                                        std::size_t limit) const {
  BlobRead read;
  RunOptions streaming = options();
  streaming.on_output = [&read, limit](std::string_view chunk) {
    const std::size_t room = limit - read.content.size();
    read.content.append(chunk.substr(0, room));
    if (chunk.size() > room) {
      read.truncated = true;
      return false;
    }
    return true;
  };
  const ProcessResult result = run(holonight_packages_build::blobCommand(context_, repo, object), streaming);
  if (read.truncated || result.succeeded()) {
    return read;
  }
  return std::unexpected(failureOf(result));
}

GitResult<std::string> GitRunner::hashBlob(const std::filesystem::path& repo, std::string_view object,
                                           std::uint64_t cap) const {
  QCryptographicHash hash(QCryptographicHash::Sha256);
  std::uint64_t total = 0;
  RunOptions streaming = options();
  streaming.on_output = [&](std::string_view chunk) {
    total += chunk.size();
    if (total > cap) {
      return false;
    }
    hash.addData(QByteArrayView(chunk.data(), static_cast<qsizetype>(chunk.size())));
    return true;
  };
  const ProcessResult result = run(holonight_packages_build::blobCommand(context_, repo, object), streaming);
  if (!result.succeeded()) {
    return std::unexpected(failureOf(result));
  }
  return hash.result().toHex().toStdString();
}

GitResult<std::vector<holonight_packages_build::DiffEntry>> GitRunner::rawDiff(const std::filesystem::path& repo,
                                                                               std::string_view baseline,
                                                                               std::string_view commit) const {
  const ProcessResult result =
      run(holonight_packages_build::rawDiffCommand(context_, repo, baseline, commit), options());
  if (!result.succeeded()) {
    return std::unexpected(failureOf(result));
  }
  auto entries = holonight_packages_build::parseRawDiff(result.output);
  if (!entries) {
    return std::unexpected(GitFailure{.error = GitError::BadOutput, .detail = {}});
  }
  return std::move(*entries);
}

GitResult<BlobRead> GitRunner::fileDiff(const std::filesystem::path& repo, std::string_view baseline,
                                        std::string_view commit, std::string_view path, std::size_t limit) const {
  BlobRead read;
  RunOptions streaming = options();
  streaming.on_output = [&read, limit](std::string_view chunk) {
    const std::size_t room = limit - read.content.size();
    read.content.append(chunk.substr(0, room));
    if (chunk.size() > room) {
      read.truncated = true;
      return false;
    }
    return true;
  };
  const ProcessResult result =
      run(holonight_packages_build::fileDiffCommand(context_, repo, baseline, commit, path), streaming);
  if (read.truncated || result.succeeded()) {
    return read;
  }
  return std::unexpected(failureOf(result));
}

GitResult<void> GitRunner::exportTree(const std::filesystem::path& repo, const std::filesystem::path& source,
                                      std::string_view commit) const {
  std::error_code ignored;
  std::filesystem::create_directories(source, ignored);
  const ProcessResult result = run(holonight_packages_build::exportCommand(context_, repo, source, commit), options());
  if (!result.succeeded()) {
    return std::unexpected(failureOf(result));
  }
  return {};
}

GitResult<bool> GitRunner::treeMatches(const std::filesystem::path& repo, const std::filesystem::path& source,
                                       std::string_view commit) const {
  const ProcessResult head = run(holonight_packages_build::headCommand(context_, repo, source), options());
  if (!head.succeeded()) {
    return std::unexpected(failureOf(head));
  }
  if (trimNewline(head.output) != commit) {
    return false;
  }
  const ProcessResult status = run(holonight_packages_build::statusCommand(context_, repo, source), options());
  if (!status.succeeded()) {
    return std::unexpected(failureOf(status));
  }
  return status.output.empty();
}

}  // namespace holonight_packages_build_runner
