#include "holonight_packages_persistence/json_batch_store.h"

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::BatchMember;
using holonight_packages_domain::BatchRecord;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::MemberState;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

std::string idOf(int number) {
  std::string digits = std::to_string(number);
  return std::string(32 - digits.size(), '0') + digits;
}

BatchMember member(std::string pkgbase, MemberState state) {
  return BatchMember{
      .pkgbase = pkgbase,
      .pkgnames = {pkgbase},
      .installed_version = "1.0-1",
      .new_version = "1.1-1",
      .build = idOf(900),
      .state = state,
      .reason = BuildReason::None,
      .reason_arg = {},
      .reason_text = {},
  };
}

BatchRecord batch(int number, BatchState state, std::int64_t createdAt) {
  BatchRecord record;
  record.id = idOf(number);
  record.state = state;
  record.created_at = createdAt;
  record.last_activity_at = createdAt;
  record.ended_at = state == BatchState::Ended ? createdAt + 5 : 0;
  record.members = {member("tool-a", MemberState::Built), member("tool-b", MemberState::Building)};
  return record;
}

std::string readAll(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

unsigned modeOf(const std::filesystem::path& path) {
  struct stat status{};
  EXPECT_EQ(::lstat(path.c_str(), &status), 0) << path;
  return status.st_mode & 07777U;
}

class JsonBatchStoreTest : public ::testing::Test {
 protected:
  JsonBatchStore store(BatchStoreLimits limits = {}) {
    return JsonBatchStore(state_, limits, [this](const std::string& line) { journal_.push_back(line); });
  }
  [[nodiscard]] std::filesystem::path file(const std::string& name) const { return state_ / "batches" / name; }

  QTemporaryDir temp_;
  std::filesystem::path state_ = std::filesystem::path(temp_.path().toStdString()) / "state" / "holonight-packages";
  std::vector<std::string> journal_;
};

// aur-bulk-update T-011, REQ-C-009, REQ-NF-002.
TEST_F(JsonBatchStoreTest, ARecordRoundTripsWithOwnerOnlyModes) {
  auto batches = store();
  BatchRecord record = batch(1, BatchState::Building, 100);
  record.reason = BuildReason::None;
  record.current = "tool-b";
  record.build_only = {"cmake"};
  record.toolchain_installed = {"git"};
  record.members.front().reason = BuildReason::BatchDependency;
  record.members.front().reason_arg = "bar";
  ASSERT_TRUE(batches.saveBatch(record).has_value());
  EXPECT_EQ(batches.loadBatch(record.id), record);
  EXPECT_EQ(modeOf(state_ / "batches"), 0700U);
  EXPECT_EQ(modeOf(file(record.id + ".json")), 0600U);
}

TEST_F(JsonBatchStoreTest, AFailedWriteLeavesThePreviousFileByteIdentical) {
  auto batches = store();
  const BatchRecord record = batch(1, BatchState::Planning, 100);
  ASSERT_TRUE(batches.saveBatch(record).has_value());
  const std::string before = readAll(file(record.id + ".json"));
  batches.setBeforeRename([] { return false; });
  BatchRecord changed = record;
  changed.state = BatchState::Reviewing;
  EXPECT_FALSE(batches.saveBatch(changed).has_value());
  EXPECT_EQ(readAll(file(record.id + ".json")), before);
}

TEST_F(JsonBatchStoreTest, InvalidIdsAndFilesAreRefusedOrSkippedAndReported) {
  auto batches = store();
  BatchRecord bad = batch(1, BatchState::Planning, 100);
  bad.id = "../escape";
  EXPECT_FALSE(batches.saveBatch(bad).has_value());
  EXPECT_EQ(batches.loadBatch("../escape"), std::nullopt);

  BatchRecord tooMany = batch(2, BatchState::Planning, 100);
  tooMany.members.assign(17, member("tool", MemberState::Queued));
  EXPECT_FALSE(batches.saveBatch(tooMany).has_value());

  ASSERT_TRUE(batches.saveBatch(batch(3, BatchState::Planning, 100)).has_value());
  const std::string good = readAll(file(idOf(3) + ".json"));
  const auto write = [&](int number, const std::string& bytes) {
    std::ofstream(file(idOf(number) + ".json"), std::ios::binary) << bytes;
  };
  std::string unknownState = good;
  unknownState.replace(unknownState.find("\"building\""), 10, "\"exploded\"");
  write(4, unknownState);
  write(5, "[1, 2, 3]");                                                  // a wrong type
  write(6, std::string((64 * 1024) + 1, ' '));                            // over 64 KiB
  write(7, std::string(good).replace(good.find(idOf(3)), 32, idOf(70)));  // the id differs from the name
  std::string seventeen = R"({"schemaVersion":1,"id":")" + idOf(8) +
                          R"(","state":"planning","reason":"","createdAt":1,"endedAt":0,"lastActivityAt":1,)"
                          R"("current":"","buildOnly":[],"toolchain":[],"cleanupDismissed":false,"members":[)";
  const std::string one = R"({"pkgbase":"x","pkgnames":["x"],"installed":"","new":"","build":"","state":"queued",)"
                          R"("reason":"","reasonArg":""})";
  for (int index = 0; index < 17; ++index) {
    seventeen += (index == 0 ? "" : ",") + one;
  }
  write(8, seventeen + "]}");

  const auto loaded = batches.loadBatches();
  ASSERT_EQ(loaded.size(), 1U);
  EXPECT_EQ(loaded.front().id, idOf(3));
  EXPECT_EQ(journal_.size(), 5U);
  EXPECT_THAT(journal_, Contains(HasSubstr(idOf(5))));
}

TEST_F(JsonBatchStoreTest, LoadBatchesReturnsTheOldestFirst) {
  auto batches = store();
  ASSERT_TRUE(batches.saveBatch(batch(1, BatchState::Planning, 300)).has_value());
  ASSERT_TRUE(batches.saveBatch(batch(2, BatchState::Ended, 100)).has_value());
  ASSERT_TRUE(batches.saveBatch(batch(3, BatchState::Built, 200)).has_value());
  std::vector<std::string> ids;
  for (const auto& record : batches.loadBatches()) {
    ids.push_back(record.id);
  }
  EXPECT_THAT(ids, ElementsAre(idOf(2), idOf(3), idOf(1)));
  EXPECT_THAT(journal_, IsEmpty());
}

// aur-bulk-update T-012, REQ-F-043, REQ-C-009.
TEST_F(JsonBatchStoreTest, TwelveEndedBatchesLeaveTheTenNewestAndOpenOnesStay) {
  {
    auto batches = store();
    for (int number = 1; number <= 12; ++number) {
      ASSERT_TRUE(batches.saveBatch(batch(number, BatchState::Ended, 1000 + number)).has_value());
    }
    ASSERT_TRUE(batches.saveBatch(batch(20, BatchState::Building, 1)).has_value());  // running, oldest
    BatchRecord offer = batch(21, BatchState::Ended, 2);  // ended long ago, cleanup offer still open
    offer.build_only = {"cmake"};
    ASSERT_TRUE(batches.saveBatch(offer).has_value());
    BatchRecord dismissed = batch(22, BatchState::Ended, 3);
    dismissed.build_only = {"cmake"};
    dismissed.cleanup_dismissed = true;
    ASSERT_TRUE(batches.saveBatch(dismissed).has_value());
    batches.prune();
  }
  // The offer survives a reopen of the store.
  auto reopened = store();
  std::vector<std::string> ids;
  for (const auto& record : reopened.loadBatches()) {
    ids.push_back(record.id);
  }
  EXPECT_THAT(ids, ElementsAre(idOf(20), idOf(21), idOf(3), idOf(4), idOf(5), idOf(6), idOf(7), idOf(8), idOf(9),
                               idOf(10), idOf(11), idOf(12)));
  const auto offer = reopened.loadBatch(idOf(21));
  ASSERT_TRUE(offer.has_value());
  EXPECT_THAT(offer->build_only, ElementsAre("cmake"));
  EXPECT_FALSE(offer->cleanup_dismissed);
}

TEST_F(JsonBatchStoreTest, RefusalTextIsOptionalTypedAndBounded) {
  auto batches = store();
  auto record = batch(42, BatchState::Ended, 100);
  auto& refused = record.members.front();
  refused.state = MemberState::Refused;
  refused.reason = BuildReason::InRepository;
  const auto path = file(record.id + ".json");
  ASSERT_TRUE(batches.saveBatch(record).has_value());
  EXPECT_EQ(readAll(path).find("reasonText"), std::string::npos);
  EXPECT_EQ(batches.loadBatch(record.id), record);
  refused.reason_text = "one is in extra";
  ASSERT_TRUE(batches.saveBatch(record).has_value());
  EXPECT_EQ(batches.loadBatch(record.id), record);
  const auto json = readAll(path);
  const auto pos = json.find("\"one is in extra\"");
  ASSERT_NE(pos, std::string::npos);
  for (const std::string& invalid : {std::string("false"), "\"" + std::string(1025, 'x') + "\""}) {
    std::ofstream(path) << std::string(json).replace(pos, refused.reason_text.size() + 2, invalid);
    EXPECT_FALSE(batches.loadBatch(record.id));
  }
  refused.reason_text = std::string(1025, 'x');
  EXPECT_FALSE(batches.saveBatch(record).has_value());
}
}  // namespace
}  // namespace holonight_packages_persistence
