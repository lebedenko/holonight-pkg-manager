#include "holonight_packages_persistence/json_build_store.h"

#include "holonight_packages_persistence/state_locations.h"

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <iterator>
#include <map>
#include <string>
#include <sys/stat.h>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::ApprovalRecord;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::DependencyKind;
using holonight_packages_domain::ReviewKind;
using ::testing::ElementsAre;

constexpr std::uint64_t kMiB = std::uint64_t{1024} * 1024;

std::string idOf(int number) {
  std::string digits = std::to_string(number);
  return std::string(32 - digits.size(), '0') + digits;
}

std::string commitOf(char digit) { return {std::string(40, digit)}; }

BuildRecord record(int number, BuildState state, std::int64_t endedAt) {
  BuildRecord result;
  result.id = idOf(number);
  result.pkgbase = "tool";
  result.pkgname = "tool";
  result.state = state;
  result.started_at = endedAt - 10;
  result.ended_at = endedAt;
  return result;
}

ApprovalRecord approval(char commitDigit, std::int64_t approvedAt) {
  return ApprovalRecord{
      .pkgbase = "tool",
      .commit = commitOf(commitDigit),
      .approved_at = approvedAt,
      .build = idOf(1),
      .review = ReviewKind::Diff,
  };
}

std::string readAll(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

// Every regular file under `root` with its content.
std::map<std::string, std::string> snapshot(const std::filesystem::path& root) {
  std::map<std::string, std::string> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    if (entry.is_regular_file()) {
      files[entry.path().lexically_relative(root).string()] = readAll(entry.path());
    }
  }
  return files;
}

TEST(JsonBuildStoreLimitsTest, AnOversizedRecordDoesNotReplaceTheReadableRecord) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  JsonBuildStore store(directory.path().toStdString(), {.record_file_max = 1024});
  auto original = record(1, BuildState::Planning, 0);
  ASSERT_TRUE(store.saveBuild(original));
  auto oversized = original;
  oversized.outputs.assign(100, std::string(30, 'a'));
  EXPECT_FALSE(store.saveBuild(oversized));
  EXPECT_EQ(store.loadBuild(original.id), original);
}

unsigned modeOf(const std::filesystem::path& path) {
  struct stat status{};
  EXPECT_EQ(::lstat(path.c_str(), &status), 0) << path;
  return status.st_mode & 07777U;
}

class JsonBuildStoreTest : public ::testing::Test {
 protected:
  QTemporaryDir temp_;
  std::filesystem::path state_ = std::filesystem::path(temp_.path().toStdString()) / "state" / "holonight-packages";
};

// aur-build-workflow T-021, REQ-NF-006, REQ-F-063.
TEST_F(JsonBuildStoreTest, DirectoriesAre0700AndFilesAre0600) {
  JsonBuildStore store(state_);
  BuildRecord build = record(1, BuildState::Building, 0);
  build.commit = commitOf('a');
  build.dependencies.push_back(DependencyEntry{
      .text = "cmake>=3.20",
      .name = "cmake",
      .kind = DependencyKind::Makedepends,
      .klass = DependencyClass::Sync,
      .repository = "extra",
      .target = "cmake",
  });
  build.build_only = {"cmake"};
  build.outputs = {"tool", "tool-libs"};
  ASSERT_TRUE(store.saveBuild(build).has_value());
  ASSERT_TRUE(store.saveApproval(approval('a', 100)).has_value());
  ASSERT_TRUE(store.createLog(build.id).has_value());

  for (const auto& entry : std::filesystem::recursive_directory_iterator(state_)) {
    EXPECT_EQ(modeOf(entry.path()), entry.is_directory() ? 0700U : 0600U) << entry.path();
  }
  EXPECT_EQ(modeOf(state_), 0700U);
  EXPECT_EQ(store.loadBuild(build.id), build);
  EXPECT_EQ(store.latestApproval("tool"), approval('a', 100));
  EXPECT_TRUE(std::filesystem::exists(state_ / "builds" / (build.id + ".json")));
  EXPECT_TRUE(std::filesystem::exists(state_ / "approvals" / "tool" / (commitOf('a') + ".json")));
  EXPECT_EQ(store.logPath(build.id), state_ / "logs" / (build.id + ".log"));
}

TEST_F(JsonBuildStoreTest, AnExistingOpenDirectoryIsRestrictedAndALinkIsRefused) {
  std::filesystem::create_directories(state_ / "builds");
  std::filesystem::permissions(state_, std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                                           std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
                                           std::filesystem::perms::others_exec);
  JsonBuildStore store(state_);
  ASSERT_TRUE(store.saveBuild(record(1, BuildState::Planning, 0)).has_value());
  EXPECT_EQ(modeOf(state_), 0700U);

  const auto elsewhere = std::filesystem::path(temp_.path().toStdString()) / "elsewhere";
  std::filesystem::create_directories(elsewhere);
  std::filesystem::create_directory_symlink(elsewhere, state_ / "logs");
  EXPECT_FALSE(store.createLog(idOf(1)).has_value());
  EXPECT_TRUE(std::filesystem::is_empty(elsewhere));
}

TEST_F(JsonBuildStoreTest, FailedApprovalWriteLeavesThePreviousFileByteIdentical) {
  JsonBuildStore store(state_);
  ASSERT_TRUE(store.saveApproval(approval('a', 100)).has_value());
  const auto file = state_ / "approvals" / "tool" / (commitOf('a') + ".json");
  const std::string before = readAll(file);

  store.setBeforeRename([] { return false; });
  EXPECT_FALSE(store.saveApproval(approval('a', 200)).has_value());
  EXPECT_EQ(readAll(file), before);
  EXPECT_EQ(snapshot(state_).size(), 1U);  // no temporary file left
  EXPECT_EQ(store.latestApproval("tool")->approved_at, 100);
}

TEST_F(JsonBuildStoreTest, ApproveWritesOnlyTheApprovalFile) {
  JsonBuildStore store(state_);
  ASSERT_TRUE(store.saveBuild(record(1, BuildState::Reviewing, 0)).has_value());
  ASSERT_TRUE(store.createLog(idOf(1)).has_value());
  auto before = snapshot(state_);

  ASSERT_TRUE(store.saveApproval(approval('b', 300)).has_value());
  auto after = snapshot(state_);
  const std::string added = "approvals/tool/" + commitOf('b') + ".json";
  ASSERT_TRUE(after.contains(added));
  after.erase(added);
  EXPECT_EQ(after, before);
}

TEST_F(JsonBuildStoreTest, TheNewestApprovalIsTheBaselineAndOnlyFiveAreKept) {
  JsonBuildStore store(state_);
  for (int index = 0; index < 7; ++index) {
    ASSERT_TRUE(store.saveApproval(approval(static_cast<char>('0' + index), 100 + index)).has_value());
  }
  EXPECT_EQ(store.latestApproval("tool")->commit, commitOf('6'));
  EXPECT_EQ(snapshot(state_ / "approvals").size(), 5U);
  EXPECT_FALSE(std::filesystem::exists(state_ / "approvals" / "tool" / (commitOf('0') + ".json")));
  EXPECT_TRUE(std::filesystem::exists(state_ / "approvals" / "tool" / (commitOf('2') + ".json")));
  EXPECT_FALSE(store.latestApproval("other").has_value());
}

TEST_F(JsonBuildStoreTest, InvalidNamesAndFilesAreRefusedOrSkipped) {
  JsonBuildStore store(state_);
  BuildRecord bad = record(1, BuildState::Planning, 0);
  bad.id = "../../escape";
  EXPECT_FALSE(store.saveBuild(bad).has_value());
  bad = record(1, BuildState::Planning, 0);
  bad.pkgbase = "..";
  EXPECT_FALSE(store.saveBuild(bad).has_value());
  ApprovalRecord badApproval = approval('a', 1);
  badApproval.pkgbase = "../x";
  EXPECT_FALSE(store.saveApproval(badApproval).has_value());
  EXPECT_FALSE(std::filesystem::exists(state_ / "approvals"));

  ASSERT_TRUE(store.saveBuild(record(2, BuildState::Failed, 5)).has_value());
  std::ofstream(state_ / "builds" / (idOf(3) + ".json")) << R"({"schemaVersion": 1, "id": 7})";
  std::ofstream(state_ / "builds" / (idOf(4) + ".json")) << std::string(300 * 1024, ' ');
  {
    // A valid record under another id's file name.
    std::ofstream copy(state_ / "builds" / (idOf(5) + ".json"));
    copy << readAll(state_ / "builds" / (idOf(2) + ".json"));
  }
  const auto records = store.loadBuilds();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records.front().id, idOf(2));
  EXPECT_FALSE(store.loadBuild(idOf(5)).has_value());
}

// aur-build-workflow T-022, REQ-F-036, REQ-NF-004.
TEST_F(JsonBuildStoreTest, TwelveBuildsLeaveTenLogsAndTheOldestAreGone) {
  JsonBuildStore store(state_);
  for (int number = 1; number <= 12; ++number) {
    ASSERT_TRUE(store.saveBuild(record(number, BuildState::Failed, 1000 + number)).has_value());
    const auto log = store.createLog(idOf(number));
    ASSERT_TRUE(log.has_value());
    std::ofstream(*log) << "line of build " << number << "\n";
  }
  store.prune();
  EXPECT_FALSE(std::filesystem::exists(store.logPath(idOf(1))));
  EXPECT_FALSE(std::filesystem::exists(store.logPath(idOf(2))));
  for (int number = 3; number <= 12; ++number) {
    EXPECT_TRUE(std::filesystem::exists(store.logPath(idOf(number)))) << number;
  }
  EXPECT_EQ(store.loadBuilds().size(), 10U);
  EXPECT_FALSE(store.loadBuild(idOf(1)).has_value());
}

TEST_F(JsonBuildStoreTest, EveryLogNameHoldsTheBuildId) {
  JsonBuildStore store(state_);
  for (int number = 1; number <= 12; ++number) {
    ASSERT_TRUE(store.saveBuild(record(number, BuildState::Installed, 1000 + number)).has_value());
    ASSERT_TRUE(store.createLog(idOf(number)).has_value());
  }
  store.prune();
  std::vector<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(state_ / "logs")) {
    names.push_back(entry.path().filename().string());
  }
  ASSERT_EQ(names.size(), 10U);
  for (const std::string& name : names) {
    const std::string buildId = name.substr(0, name.size() - 4);
    EXPECT_TRUE(name.ends_with(".log")) << name;
    EXPECT_TRUE(store.loadBuild(buildId).has_value()) << name;
  }
}

TEST_F(JsonBuildStoreTest, LogsTotalAtMost50MiBAfterTwelveBuilds) {
  JsonBuildStore store(state_);
  for (int number = 1; number <= 12; ++number) {
    ASSERT_TRUE(store.saveBuild(record(number, BuildState::Failed, 1000 + number)).has_value());
    const auto log = store.createLog(idOf(number));
    ASSERT_TRUE(log.has_value());
    std::filesystem::resize_file(*log, 6 * kMiB);  // sparse: 72 MiB in total, 60 MiB in the newest ten
  }
  store.prune();
  std::uint64_t total = 0;
  std::size_t count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(state_ / "logs")) {
    total += entry.file_size();
    ++count;
  }
  EXPECT_LE(total, 50 * kMiB);
  EXPECT_EQ(count, 8U);
  EXPECT_FALSE(std::filesystem::exists(store.logPath(idOf(4))));
  EXPECT_TRUE(std::filesystem::exists(store.logPath(idOf(5))));
}

TEST_F(JsonBuildStoreTest, PruningNeverTouchesARunningReadyOrInstallingBuild) {
  JsonBuildStore store(state_, BuildStoreLimits{
                                   .logs_kept = 1,
                                   .logs_total_max = 1,
                                   .records_kept = 1,
                                   .approvals_per_pkgbase = 5,
                                   .record_file_max = 256 * 1024,
                               });
  ASSERT_TRUE(store.saveBuild(record(1, BuildState::Building, 0)).has_value());
  ASSERT_TRUE(store.saveBuild(record(2, BuildState::Ready, 50)).has_value());
  ASSERT_TRUE(store.saveBuild(record(3, BuildState::Installing, 60)).has_value());
  ASSERT_TRUE(store.saveBuild(record(4, BuildState::Failed, 70)).has_value());
  ASSERT_TRUE(store.saveBuild(record(5, BuildState::Cancelled, 80)).has_value());
  for (int number = 1; number <= 5; ++number) {
    std::ofstream(*store.createLog(idOf(number))) << "x\n";
  }
  store.prune();
  std::vector<std::string> ids;
  for (const auto& kept : store.loadBuilds()) {
    ids.push_back(kept.id);
  }
  EXPECT_THAT(ids, ElementsAre(idOf(1), idOf(2), idOf(3), idOf(5)));
  EXPECT_TRUE(std::filesystem::exists(store.logPath(idOf(1))));  // running
  EXPECT_TRUE(std::filesystem::exists(store.logPath(idOf(3))));  // installing
}

// aur-bulk-update T-013, REQ-F-032, REQ-C-009: the additive batch key and the retention of an open batch.
TEST_F(JsonBuildStoreTest, ABatchKeyRoundTripsAndARecordWithoutItIsASingleBuild) {
  JsonBuildStore store(state_);
  BuildRecord member = record(1, BuildState::Failed, 100);
  member.batch = idOf(77);
  ASSERT_TRUE(store.saveBuild(member).has_value());
  EXPECT_EQ(store.loadBuild(member.id), member);

  // A 4b file (no "batch" key, schema version 1) is still read, as a single build.
  std::filesystem::create_directories(state_ / "builds");
  std::string file = readAll(state_ / "builds" / (member.id + ".json"));
  const auto key = file.find(",\"batch\":");
  ASSERT_NE(key, std::string::npos);
  const auto close = file.find('"', file.find(':', key) + 2);
  file.erase(key, close + 1 - key);
  std::ofstream(state_ / "builds" / (idOf(2) + ".json")) << [&] {
    std::string copy = file;
    copy.replace(copy.find(idOf(1)), 32, idOf(2));
    return copy;
  }();
  const auto single = store.loadBuild(idOf(2));
  ASSERT_TRUE(single.has_value());
  EXPECT_TRUE(single->batch.empty());

  BuildRecord bad = record(3, BuildState::Failed, 100);
  bad.batch = "not-a-batch";
  EXPECT_FALSE(store.saveBuild(bad).has_value());
}

TEST_F(JsonBuildStoreTest, TheLogOfAMemberOfAnOpenBatchSurvivesTwelveLaterBuilds) {
  JsonBuildStore store(state_);
  const std::string openBatch = idOf(500);
  store.setRetainedBatch([&](std::string_view batch) { return batch == openBatch; });
  BuildRecord member = record(1, BuildState::Failed, 10);
  member.batch = openBatch;
  ASSERT_TRUE(store.saveBuild(member).has_value());
  ASSERT_TRUE(store.createLog(member.id).has_value());
  BuildRecord closedMember = record(2, BuildState::Failed, 11);
  closedMember.batch = idOf(501);
  ASSERT_TRUE(store.saveBuild(closedMember).has_value());
  ASSERT_TRUE(store.createLog(closedMember.id).has_value());
  for (int number = 3; number <= 14; ++number) {
    ASSERT_TRUE(store.saveBuild(record(number, BuildState::Failed, 1000 + number)).has_value());
    ASSERT_TRUE(store.createLog(idOf(number)).has_value());
  }
  store.prune();
  EXPECT_TRUE(std::filesystem::exists(store.logPath(member.id)));
  EXPECT_TRUE(store.loadBuild(member.id).has_value());
  EXPECT_FALSE(std::filesystem::exists(store.logPath(closedMember.id)));
  EXPECT_FALSE(store.loadBuild(closedMember.id).has_value());
}

TEST(StateLocationsTest, StateDirFollowsXdgThenHome) {
  const auto env = [](const std::map<std::string, std::string>& values) {
    return [values](std::string_view name) -> std::optional<std::string> {
      const auto found = values.find(std::string(name));
      return found == values.end() ? std::nullopt : std::optional(found->second);
    };
  };
  EXPECT_EQ(appStateDir(env({{"XDG_STATE_HOME", "/s"}, {"HOME", "/h"}})), "/s/holonight-packages");
  EXPECT_EQ(appStateDir(env({{"XDG_STATE_HOME", ""}, {"HOME", "/h"}})), "/h/.local/state/holonight-packages");
  EXPECT_FALSE(appStateDir(env({})).has_value());
  const auto locations = buildLocations(env({{"HOME", "/h"}}));
  ASSERT_TRUE(locations.has_value());
  EXPECT_EQ(locations->artifacts(), "/h/.cache/holonight-packages/artifacts");
  EXPECT_EQ(locations->work(), "/h/.cache/holonight-packages/builds");
  EXPECT_EQ(locations->approvals(), "/h/.local/state/holonight-packages/approvals");
  EXPECT_EQ(locations->batches(), "/h/.local/state/holonight-packages/batches");
  EXPECT_FALSE(ensurePrivateDirectory("/h/a", "/h/b").has_value());
}

}  // namespace
}  // namespace holonight_packages_persistence
