// deterministic-advisor REQ-F-030, REQ-F-033: failing hooks and install scripts become execution facts through the
// real engine, inside the user namespace of userns_main.cpp. The static marker tool is the hook command and the
// scriptlet shell (/usr/bin/bash, SPIKES S-1 result 5); it exits 7 when asked to fail and always for a scriptlet.
#include "fixture_root.h"
#include "holonight_packages_transaction/alpm_transaction_engine.h"

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <iterator>
#include <string>
#include <vector>

namespace holonight_packages_transaction {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::ExecutionOutcome;
using holonight_packages_domain::ExecutionResult;
using holonight_packages_domain::FailedHookFact;
using holonight_packages_domain::FailedScriptletFact;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlanRequest;
using holonight_packages_domain::WarningToken;
using holonight_transaction_testing::FixtureRoot;
using holonight_transaction_testing::PackageSpec;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

PackageSpec pkg(const std::string& name) {
  PackageSpec spec;
  spec.name = name;
  spec.files = {{"usr/share/" + name + "/file", name}};
  return spec;
}

class UsernsFactsTest : public ::testing::Test {
 public:
  UsernsFactsTest() {
    fs::create_directories(world_.installRoot() / "usr/bin");
    fs::create_directories(world_.installRoot() / "tmp");
    for (const char* tool : {"usr/bin/marker", "usr/bin/bash"}) {
      fs::copy_file(HOLONIGHT_TEST_MARKER_TOOL, world_.installRoot() / tool);
      fs::permissions(world_.installRoot() / tool, fs::perms::owner_all);
    }
    world_.writeConf({}, "Never");
  }

  ExecutionResult remove(const std::string& name) {
    AlpmTransactionEngine engine(world_.config(),
                                 [this](LogLevel, const std::string& line) { journal_.push_back(line); });
    const PlanRequest request{.action = PlanAction::Remove, .names = {name}};
    auto plan = engine.resolve(request);
    EXPECT_TRUE(plan.has_value());
    return plan ? engine.execute(request, *plan, {}) : ExecutionResult{};
  }

  // True when a file under `dir` contains `needle`.
  static bool anyFileContains(const fs::path& dir, const std::string& needle) {
    std::error_code error;
    for (const auto& entry : fs::recursive_directory_iterator(dir, error)) {
      if (!entry.is_regular_file()) {
        continue;
      }
      std::ifstream stream(entry.path(), std::ios::binary);
      const std::string content((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
      if (content.contains(needle)) {
        return true;
      }
    }
    return false;
  }

  FixtureRoot world_;
  std::vector<std::string> journal_;
};

TEST_F(UsernsFactsTest, AFailingHookIsAFactWithItsNameAndFile) {
  world_.installPackage(pkg("app"));
  world_.writeHook("20-fails.hook",
                   "[Trigger]\nOperation = Remove\nType = Package\nTarget = app\n[Action]\nWhen = PostTransaction\n"
                   "Exec = /usr/bin/marker /marker-fails fail\n");
  world_.writeHook("30-passes.hook",
                   "[Trigger]\nOperation = Remove\nType = Package\nTarget = app\n[Action]\nWhen = PostTransaction\n"
                   "Exec = /usr/bin/marker /marker-passes\n");
  const ExecutionResult result = remove("app");
  ASSERT_EQ(result.outcome, ExecutionOutcome::Succeeded);
  EXPECT_THAT(
      result.facts.failed_hooks,
      ElementsAre(FailedHookFact{.name = "20-fails.hook", .file_path = (world_.hookDir() / "20-fails.hook").string()}));
  EXPECT_THAT(result.facts.failed_scriptlets, IsEmpty());
  EXPECT_TRUE(result.facts.commit_started);
  EXPECT_THAT(result.warnings, ElementsAre(WarningToken::HookFailed));
}

TEST_F(UsernsFactsTest, AFailingInstallScriptIsAFactOfItsPackageOperation) {
  PackageSpec spec = pkg("scripted");
  spec.install = "post_remove() {\n  exit 1\n}\n";
  world_.installPackage(spec);
  const ExecutionResult result = remove("scripted");
  ASSERT_EQ(result.outcome, ExecutionOutcome::Succeeded);
  EXPECT_THAT(result.facts.failed_scriptlets,
              ElementsAre(FailedScriptletFact{.package = "scripted", .operation = "remove"}));
  EXPECT_THAT(result.facts.failed_hooks, IsEmpty());
  EXPECT_THAT(result.warnings, ElementsAre(WarningToken::HookFailed));
}

TEST_F(UsernsFactsTest, ACleanRemovalHasNoFailureFacts) {
  world_.installPackage(pkg("plain"));
  const ExecutionResult result = remove("plain");
  ASSERT_EQ(result.outcome, ExecutionOutcome::Succeeded);
  EXPECT_THAT(result.facts.failed_hooks, IsEmpty());
  EXPECT_THAT(result.facts.failed_scriptlets, IsEmpty());
  EXPECT_THAT(result.warnings, IsEmpty());
}

// REQ-F-033: the facts stay in memory. Nothing the transaction core writes (database, cache, its journal) holds the
// recorded hook name or .pacsave path; libalpm's own pacman log is not the helper's file and is not checked.
TEST_F(UsernsFactsTest, TheRecordedFactsAreWrittenToNoFileAndNoJournalLine) {
  PackageSpec spec = pkg("saved");
  spec.files["etc/saved.conf"] = "shipped\n";
  spec.backup = {"etc/saved.conf"};
  world_.installPackage(spec);
  fs::create_directories(world_.installRoot() / "etc");
  std::ofstream(world_.installRoot() / "etc/saved.conf") << "edited\n";
  world_.writeHook("40-unique-hookname.hook",
                   "[Trigger]\nOperation = Remove\nType = Package\nTarget = saved\n[Action]\nWhen = PostTransaction\n"
                   "Exec = /usr/bin/marker /marker fail\n");
  const ExecutionResult result = remove("saved");
  ASSERT_EQ(result.outcome, ExecutionOutcome::Succeeded);
  ASSERT_EQ(result.facts.failed_hooks.size(), 1U);
  ASSERT_EQ(result.facts.pacsave.size(), 1U);
  for (const std::string& needle : {std::string("40-unique-hookname"), result.facts.pacsave[0]}) {
    EXPECT_FALSE(anyFileContains(world_.dbPath(), needle)) << needle;
    EXPECT_FALSE(anyFileContains(world_.cacheDir(), needle)) << needle;
    for (const std::string& line : journal_) {
      EXPECT_EQ(line.find("40-unique-hookname"), std::string::npos) << line;
    }
  }
}

}  // namespace
}  // namespace holonight_packages_transaction
