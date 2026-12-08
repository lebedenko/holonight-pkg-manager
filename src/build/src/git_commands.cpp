#include "holonight_packages_build/git_commands.h"

#include <utility>

namespace holonight_packages_build {
namespace {

std::vector<std::string> environment(const GitContext& context) {
  return {
      "PATH=/usr/bin",
      "HOME=" + context.home.string(),
      "LC_ALL=C",
      "GIT_TERMINAL_PROMPT=0",
      "GIT_OPTIONAL_LOCKS=0",
      "GIT_CONFIG_GLOBAL=/dev/null",
      "GIT_CONFIG_SYSTEM=/dev/null",
      "GIT_CONFIG_NOSYSTEM=1",
      "GIT_ASKPASS=/bin/false",
  };
}

// The common arguments, before the sub-command. Only https is allowed; a file:// base adds the file protocol and a
// loopback http base adds http, for tests and for nothing else (the Phase 4a override rule).
std::vector<std::string> common(const GitContext& context) {
  std::vector<std::string> arguments{
      "/usr/bin/git",
      "--no-pager",
      "--literal-pathspecs",
      "--no-replace-objects",
  };
  const auto option = [&arguments](std::string value) {
    arguments.emplace_back("-c");
    arguments.push_back(std::move(value));
  };
  option("core.hooksPath=/dev/null");
  option("core.fsmonitor=false");
  option("core.untrackedCache=false");
  option("credential.helper=");
  option("protocol.allow=never");
  option("protocol.https.allow=always");
  if (context.base.starts_with("file://")) {
    option("protocol.file.allow=always");
  }
  if (context.base.starts_with("http://127.0.0.1:") || context.base.starts_with("http://127.0.0.1/")) {
    option("protocol.http.allow=always");
  }
  option("http.lowSpeedLimit=" + std::to_string(context.limits.git_low_speed_limit));
  option("http.lowSpeedTime=" + std::to_string(context.limits.git_low_speed_time));
  option("transfer.fsckObjects=true");
  option("fetch.fsckObjects=true");
  option("diff.external=");
  option("advice.detachedHead=false");
  option("submodule.recurse=false");
  return arguments;
}

GitCommand make(const GitContext& context, std::vector<std::string> tail) {
  GitCommand command{.arguments = common(context), .environment = environment(context)};
  for (std::string& argument : tail) {
    command.arguments.push_back(std::move(argument));
  }
  return command;
}

std::string atRepo(const std::filesystem::path& repo) { return repo.string(); }

}  // namespace

std::string repositoryUrl(std::string_view base, std::string_view pkgbase) {
  std::string url(base);
  if (!url.ends_with('/')) {
    url += '/';
  }
  url += pkgbase;
  url += ".git";
  return url;
}

GitCommand cloneCommand(const GitContext& context, std::string_view pkgbase, const std::filesystem::path& repo) {
  return make(context, {
                           "clone",
                           "--no-checkout",
                           "--no-tags",
                           "--single-branch",
                           "--no-recurse-submodules",
                           "--origin",
                           "origin",
                           "--",
                           repositoryUrl(context.base, pkgbase),
                           repo.string(),
                       });
}

GitCommand pinCommand(const GitContext& context, const std::filesystem::path& repo) {
  return make(context, {"-C", atRepo(repo), "rev-parse", "--verify", "--end-of-options", "HEAD^{commit}"});
}

GitCommand baselineCommand(const GitContext& context, const std::filesystem::path& repo, std::string_view baseline) {
  return make(context, {"-C", atRepo(repo), "cat-file", "-e", std::string(baseline) + "^{commit}"});
}

GitCommand lsTreeCommand(const GitContext& context, const std::filesystem::path& repo, std::string_view commit) {
  return make(context, {"-C", atRepo(repo), "ls-tree", "-r", "-z", "--long", std::string(commit)});
}

GitCommand blobCommand(const GitContext& context, const std::filesystem::path& repo, std::string_view object) {
  return make(context, {"-C", atRepo(repo), "cat-file", "blob", std::string(object)});
}

GitCommand rawDiffCommand(const GitContext& context, const std::filesystem::path& repo, std::string_view baseline,
                          std::string_view commit) {
  return make(context, {
                           "-C",
                           atRepo(repo),
                           "diff",
                           "--raw",
                           "-z",
                           "--no-renames",
                           "--no-abbrev",
                           "--no-ext-diff",
                           "--no-textconv",
                           std::string(baseline),
                           std::string(commit),
                       });
}

GitCommand fileDiffCommand(const GitContext& context, const std::filesystem::path& repo, std::string_view baseline,
                           std::string_view commit, std::string_view path) {
  return make(context, {
                           "-C",
                           atRepo(repo),
                           "diff",
                           "--no-ext-diff",
                           "--no-textconv",
                           "--no-color",
                           "--no-renames",
                           "-U3",
                           std::string(baseline),
                           std::string(commit),
                           "--",
                           std::string(path),
                       });
}

GitCommand exportCommand(const GitContext& context, const std::filesystem::path& repo,
                         const std::filesystem::path& source, std::string_view commit) {
  return make(context, {
                           "--git-dir=" + (repo / ".git").string(),
                           "--work-tree=" + source.string(),
                           "checkout",
                           "--force",
                           "--quiet",
                           std::string(commit),
                           "--",
                           ".",
                       });
}

GitCommand statusCommand(const GitContext& context, const std::filesystem::path& repo,
                         const std::filesystem::path& source) {
  return make(context, {
                           "--git-dir=" + (repo / ".git").string(),
                           "--work-tree=" + source.string(),
                           "status",
                           "--porcelain=v1",
                           "-z",
                           "--untracked-files=all",
                           "--ignored=no",
                       });
}

GitCommand headCommand(const GitContext& context, const std::filesystem::path& repo,
                       const std::filesystem::path& source) {
  return make(context, {
                           "--git-dir=" + (repo / ".git").string(),
                           "--work-tree=" + source.string(),
                           "rev-parse",
                           "--verify",
                           "--end-of-options",
                           "HEAD^{commit}",
                       });
}

}  // namespace holonight_packages_build
