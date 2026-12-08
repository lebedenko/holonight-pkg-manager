#include "holonight_packages_build/git_commands.h"

#include <algorithm>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build {
namespace {

using ::testing::Contains;
using ::testing::Not;

bool hasOption(const GitCommand& command, const std::string& option) {
  for (std::size_t index = 0; index + 1 < command.arguments.size(); ++index) {
    if (command.arguments[index] == "-c" && command.arguments[index + 1] == option) {
      return true;
    }
  }
  return false;
}

// The last `count` arguments.
std::vector<std::string> tail(const GitCommand& command, std::size_t count) {
  return {command.arguments.end() - static_cast<std::ptrdiff_t>(count), command.arguments.end()};
}

GitContext context(std::string base = std::string(kProductionAurBase)) {
  return GitContext{.base = std::move(base), .home = "/work/gitenv", .limits = {}};
}

// aur-build-workflow T-014, REQ-F-002, REQ-F-003.
TEST(GitCommandsTest, ProductionBaseAndNameGiveTheAurUrl) {
  EXPECT_EQ(repositoryUrl(kProductionAurBase, "tool-git"), "https://aur.archlinux.org/tool-git.git");
  EXPECT_EQ(repositoryUrl("https://aur.archlinux.org", "tool"), "https://aur.archlinux.org/tool.git");
  const GitCommand clone = cloneCommand(context(), "tool-git", "/work/repo");
  EXPECT_EQ(clone.arguments.front(), "/usr/bin/git");
  EXPECT_EQ(tail(clone, 10), (std::vector<std::string>{"clone", "--no-checkout", "--no-tags", "--single-branch",
                                                       "--no-recurse-submodules", "--origin", "origin", "--",
                                                       "https://aur.archlinux.org/tool-git.git", "/work/repo"}));
  EXPECT_THAT(clone.arguments, Contains("https://aur.archlinux.org/tool-git.git"));
  EXPECT_EQ(clone.arguments.back(), "/work/repo");
  EXPECT_THAT(clone.environment, Contains("GIT_CONFIG_GLOBAL=/dev/null"));
  EXPECT_THAT(clone.environment, Contains("GIT_TERMINAL_PROMPT=0"));
  EXPECT_THAT(clone.environment, Contains("HOME=/work/gitenv"));
  EXPECT_EQ(clone.environment.size(), 9U);
  EXPECT_TRUE(hasOption(clone, "core.hooksPath=/dev/null"));
  EXPECT_TRUE(hasOption(clone, "protocol.allow=never"));
  EXPECT_TRUE(hasOption(clone, "protocol.https.allow=always"));
  EXPECT_TRUE(hasOption(clone, "transfer.fsckObjects=true"));
}

TEST(GitCommandsTest, TheLowSpeedOptionsAreInTheCloneCommand) {
  const GitCommand clone = cloneCommand(context(), "tool", "/work/repo");
  EXPECT_TRUE(hasOption(clone, "http.lowSpeedLimit=17"));
  EXPECT_TRUE(hasOption(clone, "http.lowSpeedTime=60"));
}

TEST(GitCommandsTest, FileProtocolIsAddedOnlyForAFileBase) {
  EXPECT_TRUE(hasOption(cloneCommand(context("file:///tmp/aur/"), "tool", "/r"), "protocol.file.allow=always"));
  EXPECT_FALSE(hasOption(cloneCommand(context(), "tool", "/r"), "protocol.file.allow=always"));
  EXPECT_FALSE(hasOption(cloneCommand(context(), "tool", "/r"), "protocol.http.allow=always"));
  EXPECT_TRUE(hasOption(cloneCommand(context("http://127.0.0.1:8080/"), "tool", "/r"), "protocol.http.allow=always"));
  EXPECT_FALSE(hasOption(cloneCommand(context("http://127.0.0.1.evil/"), "tool", "/r"), "protocol.http.allow=always"));
  EXPECT_FALSE(hasOption(cloneCommand(context("http://example.org/"), "tool", "/r"), "protocol.http.allow=always"));
}

TEST(GitCommandsTest, ReadsUseObjectIdsAndTheExportTargetsTheBox) {
  const GitContext git = context();
  EXPECT_EQ(tail(blobCommand(git, "/work/repo", "abc"), 5),
            (std::vector<std::string>{"-C", "/work/repo", "cat-file", "blob", "abc"}));
  EXPECT_THAT(rawDiffCommand(git, "/work/repo", "a", "b").arguments, Contains("--no-abbrev"));
  EXPECT_EQ(tail(fileDiffCommand(git, "/work/repo", "a", "b", "PKGBUILD"), 2),
            (std::vector<std::string>{"--", "PKGBUILD"}));
  const GitCommand exported = exportCommand(git, "/work/repo", "/work/box/src", "c0ffee");
  EXPECT_THAT(exported.arguments, Contains("--git-dir=/work/repo/.git"));
  EXPECT_THAT(exported.arguments, Contains("--work-tree=/work/box/src"));
  EXPECT_EQ(tail(exported, 6), (std::vector<std::string>{"checkout", "--force", "--quiet", "c0ffee", "--", "."}));
  EXPECT_THAT(statusCommand(git, "/work/repo", "/work/box/src").arguments, Contains("--untracked-files=all"));
  EXPECT_THAT(pinCommand(git, "/work/repo").arguments, Contains("HEAD^{commit}"));
  EXPECT_THAT(baselineCommand(git, "/work/repo", "abc").arguments, Contains("abc^{commit}"));
  EXPECT_THAT(lsTreeCommand(git, "/work/repo", "abc").arguments, Not(Contains("--name-only")));
}

}  // namespace
}  // namespace holonight_packages_build
