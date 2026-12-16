#include "batch_engine_rig.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <set>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::MemberState;
using holonight_packages_testing::BatchEngineRig;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr std::string_view kCaller = ":1.42";

void installAsDependencies(BatchEngineRig& rig, const std::vector<std::string>& names) {
  for (const std::string& name : names) {
    rig.build.oracle->installed[name] = {.package = name, .repository = {}};
    rig.build.installed->install(name, "1.0-1", true);
  }
}

// Through plan (a) and the builds; returns the built batch.
std::string builtWithDependencies(BatchEngineRig& rig, const std::vector<std::string>& pkgbases,
                                  const std::vector<std::string>& planA) {
  const std::string batch = rig.planned(pkgbases);
  rig.approveAll(batch);
  EXPECT_FALSE(rig.engine().continueReview(batch).missing.empty());
  installAsDependencies(rig, planA);
  EXPECT_TRUE(rig.engine().startBuilds(batch).ok());
  rig.waitWhile(batch, BatchState::Building);
  return batch;
}

std::vector<std::string> pkgnamesOf(const BatchInstallReply& reply) {
  std::vector<std::string> names;
  names.reserve(reply.files.size());
  for (const auto& file : reply.files) {
    names.push_back(file.file.pkgname);
  }
  return names;
}

// aur-bulk-update T-026, REQ-F-038, REQ-F-039.
TEST(BatchEngineInstallTest, OnlyInstalledOutputsAreSelected) {
  BatchEngineRig rig;
  rig.member("suite", {}, {"suite", "suite-extra"}, {"suite"});
  rig.member("tool");
  const std::string batch = rig.built({"suite", "tool"});
  ASSERT_EQ(rig.record(batch).state, BatchState::Built);
  const auto reply = rig.engine().beginInstall(batch, {"suite", "tool"}, kCaller);
  ASSERT_TRUE(reply.result.ok()) << reply.result.text;
  EXPECT_THAT(pkgnamesOf(reply), ElementsAre("suite", "tool"));
  EXPECT_EQ(rig.record(batch).state, BatchState::Installing);
  EXPECT_EQ(rig.memberOf(batch, "suite").state, MemberState::Installing);
  EXPECT_EQ(rig.build.record(rig.memberOf(batch, "tool").build)->state, BuildState::Installing);
  // The helper reports the transaction; the batch ends installed.
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Installed, kCaller).ok());
  EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
  EXPECT_EQ(rig.record(batch).reason, BuildReason::Installed);
  EXPECT_EQ(rig.memberOf(batch, "tool").state, MemberState::Installed);
  EXPECT_EQ(rig.build.record(rig.memberOf(batch, "tool").build)->state, BuildState::Installed);
}

TEST(BatchEngineInstallTest, AnUncheckedMemberStaysBuiltAndARefusalReturnsToBuilt) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.built({"one", "two"});
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one", "two"}, kCaller).result.ok());
  // REQ-F-041: a refused preview names packages; the user unchecks them and prepares again.
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Refused, kCaller).ok());
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Built);
  const auto again = rig.engine().beginInstall(batch, {"one"}, kCaller);
  ASSERT_TRUE(again.result.ok());
  EXPECT_THAT(pkgnamesOf(again), ElementsAre("one"));
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Built);
}

// REQ-F-042.
TEST(BatchEngineInstallTest, ADeniedInstallKeepsEveryArtifactAndEndsTheBatch) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.built({"one", "two"});
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one", "two"}, kCaller).result.ok());
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::NotAuthorized, kCaller).ok());
  EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
  for (const auto& member : rig.record(batch).members) {
    EXPECT_EQ(member.state, MemberState::Built);
    EXPECT_TRUE(rig.build.artifacts->load(member.build).has_value());
    EXPECT_EQ(rig.build.record(member.build)->state, BuildState::Ready);
  }
  EXPECT_FALSE(rig.engine().running());
}

// REQ-F-043.
TEST(BatchEngineInstallTest, AFailedInstallStillOffersTheCleanup) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  rig.member("one", {"makedepends = cmake"});
  const std::string batch = builtWithDependencies(rig, {"one"}, {"cmake"});
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one"}, kCaller).result.ok());
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Failed, kCaller).ok());
  EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
  EXPECT_THAT(rig.engine().cleanup(batch), ElementsAre("cmake"));
}

// REQ-F-044.
TEST(BatchEngineInstallTest, OnlyTheUnrequiredBuildOnlyPackageIsOffered) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  rig.build.oracle->sync["ninja"] = {.package = "ninja", .repository = "extra"};
  rig.member("one", {"makedepends = cmake", "makedepends = ninja"});
  const std::string batch = builtWithDependencies(rig, {"one"}, {"cmake", "ninja"});
  rig.build.installed->packages["ninja"].required_by = {"app"};
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one"}, kCaller).result.ok());
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Installed, kCaller).ok());
  EXPECT_THAT(rig.engine().cleanup(batch), ElementsAre("cmake"));
}

TEST(BatchEngineInstallTest, ToolchainAndPreinstalledPackagesAreNeverOffered) {
  BatchEngineRig rig;
  rig.build.oracle->sync["fakeroot"] = {.package = "fakeroot", .repository = "core"};
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  installAsDependencies(rig, {"meson"});
  rig.member("one", {"makedepends = fakeroot", "makedepends = cmake", "makedepends = meson"});
  const std::string batch = builtWithDependencies(rig, {"one"}, {"fakeroot", "cmake"});
  EXPECT_THAT(rig.record(batch).build_only, ElementsAre("cmake", "fakeroot"));
  // base-devel names fakeroot by the time of the cleanup: a toolchain member is never offered.
  rig.build.oracle->members["base-devel"] = {"make", "fakeroot"};
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one"}, kCaller).result.ok());
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Installed, kCaller).ok());
  EXPECT_THAT(rig.engine().cleanup(batch), ElementsAre("cmake"));
}

TEST(BatchEngineInstallTest, APlanAPackageIsOffered) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  rig.member("one", {"makedepends = cmake"});
  rig.member("two");
  const std::string batch = builtWithDependencies(rig, {"one", "two"}, {"cmake"});
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one", "two"}, kCaller).result.ok());
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Installed, kCaller).ok());
  EXPECT_THAT(rig.engine().cleanup(batch), ElementsAre("cmake"));
  ASSERT_TRUE(rig.engine().dismissCleanup(batch).ok());
  EXPECT_THAT(rig.engine().cleanup(batch), IsEmpty());
  EXPECT_TRUE(rig.record(batch).cleanup_dismissed);
}

TEST(BatchEngineInstallTest, DiscardEndsTheBatchAndRemovesTheArtifacts) {
  BatchEngineRig rig;
  rig.member("one");
  const std::string batch = rig.built({"one"});
  ASSERT_TRUE(rig.engine().discard(batch).ok());
  EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
  EXPECT_EQ(rig.record(batch).reason, BuildReason::Discarded);
  EXPECT_FALSE(rig.build.artifacts->load(rig.memberOf(batch, "one").build).has_value());
}

// REQ-C-009: a whole run writes only build, batch, approval, log and artifact entries.
TEST(BatchEngineBuildTest, AFullRunInATempHomeCreatesOnlyBatchApprovalLogAndArtifactEntries) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.built({"one", "two"});
  ASSERT_TRUE(rig.engine().beginInstall(batch, {"one", "two"}, kCaller).result.ok());
  ASSERT_TRUE(rig.engine().endInstall(batch, BatchInstallOutcome::Installed, kCaller).ok());
  std::set<std::string> kinds;
  for (const auto& top : {rig.build.state, rig.build.cache}) {
    for (const auto& entry : std::filesystem::directory_iterator(top)) {
      kinds.insert(std::filesystem::relative(entry.path(), rig.build.root).string());
    }
  }
  for (const std::string& kind : kinds) {
    EXPECT_TRUE(kind == "state/holonight-packages/builds" || kind == "state/holonight-packages/batches" ||
                kind == "state/holonight-packages/approvals" || kind == "state/holonight-packages/logs" ||
                kind == "cache/holonight-packages/artifacts" || kind == "cache/holonight-packages/builds")
        << kind;
  }
  EXPECT_TRUE(kinds.contains("state/holonight-packages/batches"));
  EXPECT_TRUE(std::filesystem::is_empty(rig.build.cache / "builds"));
}

}  // namespace
}  // namespace holonight_packages_build_runner
