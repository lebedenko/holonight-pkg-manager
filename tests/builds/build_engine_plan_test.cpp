#include "build_engine_rig.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::ReviewKind;
using holonight_packages_testing::BuildEngineRig;
using holonight_packages_testing::buildIdOf;
using holonight_packages_testing::GitFixture;
using holonight_packages_testing::readFile;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

std::size_t approvalFiles(const BuildEngineRig& rig) {
  std::size_t count = 0;
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(rig.state / "approvals", error);
       !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
    count += it->is_regular_file() ? 1 : 0;
  }
  return count;
}

// aur-build-workflow T-027, REQ-F-004.
TEST(BuildEnginePlanTest, InvalidNamesAreRefusedBeforeAnyClone) {
  BuildEngineRig rig;
  for (const std::string name : {"../tool", "https://aur.archlinux.org/tool.git", "-rf", "tool;rm", ""}) {
    const auto reply = rig.plan(name);
    EXPECT_EQ(reply.result.reason, BuildReason::InvalidName) << name;
    EXPECT_FALSE(reply.build.has_value());
  }
  EXPECT_TRUE(rig.processes->runs.empty());
  EXPECT_TRUE(rig.aur.requests.empty());
  EXPECT_EQ(rig.probe_calls, 0);
  EXPECT_TRUE(rig.engine().list().empty());
}

// REQ-F-005.
TEST(BuildEnginePlanTest, DisabledRefusesWithTheTextAndNoRequest) {
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.aur_enabled = false;
  const auto reply = rig.plan("tool");
  EXPECT_EQ(reply.result.reason, BuildReason::AurDisabled);
  EXPECT_EQ(reply.result.text, "AUR is disabled");
  EXPECT_TRUE(rig.aur.requests.empty());
  EXPECT_TRUE(rig.processes->runs.empty());
}

TEST(BuildEnginePlanTest, DisabledLeavesAurStatusByteIdentical) {
  BuildEngineRig rig;
  std::filesystem::create_directories(rig.cache);
  const auto status = rig.cache / "aur-status.json";
  std::ofstream(status) << R"({"schemaVersion":1,"entries":[]})";
  const std::string before = readFile(status);
  rig.aur_enabled = false;
  EXPECT_EQ(rig.plan("tool").result.reason, BuildReason::AurDisabled);
  EXPECT_EQ(readFile(status), before);
  EXPECT_FALSE(std::filesystem::exists(rig.cache / "builds"));
}

// REQ-F-014.
TEST(BuildEnginePlanTest, ASyncPackageIsRefusedNamingTheRepository) {
  BuildEngineRig rig;
  rig.oracle->sync["vim"] = {.package = "vim", .repository = "extra"};
  const auto reply = rig.plan("vim");
  EXPECT_EQ(reply.result.reason, BuildReason::InRepository);
  EXPECT_THAT(reply.result.text, HasSubstr("(extra)"));
  EXPECT_TRUE(rig.aur.requests.empty());
}

// REQ-F-013.
TEST(BuildEnginePlanTest, AarchOnlyOnX86IsRefused) {
  BuildEngineRig rig;
  rig.aur.add("armtool");
  rig.fixture.commit("armtool", {
                                    {"PKGBUILD", GitFixture::pkgbuild("armtool")},
                                    {".SRCINFO", GitFixture::srcinfo("armtool", "1.0", "aarch64")},
                                });
  const auto reply = rig.plan("armtool");
  EXPECT_EQ(reply.result.reason, BuildReason::ArchUnsupported);
  ASSERT_TRUE(reply.build.has_value());
  EXPECT_EQ(reply.build->state, BuildState::Failed);
  EXPECT_TRUE(rig.processes->starts.empty());
  EXPECT_FALSE(std::filesystem::exists(rig.work(reply.build->id)));

  rig.aur.add("anytool");
  rig.fixture.commit("anytool", {
                                    {"PKGBUILD", GitFixture::pkgbuild("anytool")},
                                    {".SRCINFO", GitFixture::srcinfo("anytool", "1.0", "any")},
                                });
  EXPECT_TRUE(rig.plan("anytool").result.ok());
}

// REQ-F-015.
TEST(BuildEnginePlanTest, MissingSrcinfoIsRefusedWithZeroHelperCalls) {
  BuildEngineRig rig;
  rig.aur.add("bare");
  rig.fixture.commit("bare", {{"PKGBUILD", GitFixture::pkgbuild("bare")}});
  const auto reply = rig.plan("bare");
  EXPECT_EQ(reply.result.reason, BuildReason::BadSrcinfo);
  EXPECT_TRUE(rig.processes->starts.empty());

  rig.aur.add("broken");
  rig.fixture.commit("broken", {{".SRCINFO", "pkgbase = broken\n\tpkgdesc =\n\npkgname = broken\n"}});
  EXPECT_EQ(rig.plan("broken").result.reason, BuildReason::BadSrcinfo);
}

// REQ-F-016.
TEST(BuildEnginePlanTest, AMissingRepositoryLeavesNoWorkDirectory) {
  BuildEngineRig rig;
  rig.aur.add("ghost");
  const auto reply = rig.plan("ghost");
  EXPECT_EQ(reply.result.reason, BuildReason::NotFound);
  ASSERT_TRUE(reply.build.has_value());
  EXPECT_FALSE(std::filesystem::exists(rig.work(reply.build->id)));
  EXPECT_EQ(rig.plan("unknown").result.reason, BuildReason::NotFound);  // the AUR does not know it
}

// REQ-F-052.
TEST(BuildEnginePlanTest, AForeignInstalledPackageOffersUpdate) {
  BuildEngineRig rig;
  rig.recipe("tool", "1.1");
  rig.installed->install("tool", "1.0-1");
  const auto install = rig.plan("tool");
  EXPECT_EQ(install.result.reason, BuildReason::AlreadyInstalled);
  EXPECT_THAT(install.result.text, HasSubstr("Use Update"));
  const auto update = rig.plan("tool", BuildKind::Update);
  ASSERT_TRUE(update.result.ok()) << update.result.text;
  EXPECT_EQ(update.build->kind, BuildKind::Update);
  EXPECT_EQ(update.build->state, BuildState::Reviewing);
  EXPECT_EQ(update.review_kind, ReviewKind::Full);  // no approval yet
  ASSERT_EQ(update.outputs.size(), 1U);
  EXPECT_TRUE(update.outputs.front().installed);
  EXPECT_EQ(update.outputs.front().version, "1.1-1");
  ASSERT_TRUE(rig.engine().cancel(update.build->id).ok());
  EXPECT_EQ(rig.plan("other", BuildKind::Update).result.reason, BuildReason::NotForeign);
}

// T-028, REQ-F-009, REQ-F-010.
TEST(BuildEnginePlanTest, AurOnlyDependencyIsRefusedWithZeroHelperCallsAndUnitStarts) {
  BuildEngineRig rig;
  rig.recipe("tool", "1.0", {"depends = libfoo-aur>=2", "makedepends = cmake"});
  rig.aur.add("libfoo-aur");
  rig.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  const auto reply = rig.plan("tool");
  EXPECT_EQ(reply.result.reason, BuildReason::UnsatisfiedDependencies);
  EXPECT_THAT(reply.result.text, HasSubstr("libfoo-aur"));
  const auto entry =
      std::ranges::find(reply.dependencies, "libfoo-aur", &holonight_packages_domain::DependencyEntry::name);
  ASSERT_NE(entry, reply.dependencies.end());
  EXPECT_EQ(entry->klass, DependencyClass::AurOnly);
  EXPECT_TRUE(rig.processes->starts.empty());
  // One lookup for the name, one batch for the unsatisfied names; no record is followed further.
  ASSERT_EQ(rig.aur.requests.size(), 2U);
  EXPECT_THAT(rig.aur.requests.back(), ElementsAre("libfoo-aur"));
  EXPECT_EQ(reply.build->state, BuildState::Failed);
}

TEST(BuildEnginePlanTest, TwoUnsatisfiedNamesAreBothReturned) {
  BuildEngineRig rig;
  rig.recipe("tool", "1.0", {"depends = alpha-aur", "makedepends = beta-missing"});
  rig.aur.add("alpha-aur");
  const auto reply = rig.plan("tool");
  EXPECT_EQ(reply.result.reason, BuildReason::UnsatisfiedDependencies);
  EXPECT_THAT(reply.result.text, HasSubstr("alpha-aur, beta-missing"));
}

// REQ-F-021.
TEST(BuildEnginePlanTest, ClosingTheReviewWritesNoApproval) {
  BuildEngineRig rig;
  rig.recipe("tool");
  const auto reply = rig.plan("tool");
  ASSERT_TRUE(reply.result.ok()) << reply.result.text;
  EXPECT_TRUE(rig.engine().cancel(reply.build->id).ok());
  EXPECT_EQ(approvalFiles(rig), 0U);
  EXPECT_EQ(rig.record(reply.build->id)->state, BuildState::Cancelled);
  EXPECT_FALSE(std::filesystem::exists(rig.work(reply.build->id)));
}

TEST(BuildEnginePlanTest, ApproveWritesOneRecord) {
  BuildEngineRig rig;
  const std::string commit = rig.recipe("tool");
  const auto reply = rig.plan("tool");
  ASSERT_TRUE(reply.result.ok());
  EXPECT_EQ(reply.build->commit, commit);
  EXPECT_EQ(rig.engine().approve(reply.build->id, std::string(40, 'a')).reason, BuildReason::CommitMismatch);
  EXPECT_EQ(approvalFiles(rig), 0U);
  EXPECT_TRUE(rig.engine().approve(reply.build->id, commit).ok());
  EXPECT_TRUE(rig.engine().approve(reply.build->id, commit).ok());
  EXPECT_EQ(approvalFiles(rig), 1U);
  const auto approval = rig.store->latestApproval("tool");
  ASSERT_TRUE(approval.has_value());
  EXPECT_EQ(approval->commit, commit);
  EXPECT_EQ(approval->build, reply.build->id);
  EXPECT_TRUE(rig.record(reply.build->id)->approved);
  EXPECT_EQ(rig.engine().approve(buildIdOf(99), commit).reason, BuildReason::UnknownBuild);
}

// REQ-F-020, REQ-F-053.
TEST(BuildEnginePlanTest, ARebuildShowsTheNewCommitDiffAndStartsOnlyAfterApproval) {
  BuildEngineRig rig;
  const std::string first = rig.recipe("tool-git", "r1.aaa");
  const auto install = rig.plan("tool-git");
  ASSERT_TRUE(install.result.ok());
  ASSERT_TRUE(rig.engine().approve(install.build->id, first).ok());
  ASSERT_TRUE(rig.engine().cancel(install.build->id).ok());
  rig.installed->install("tool-git", "r1.aaa-1");
  rig.clock->advance(std::chrono::hours(1));  // the second approval is the newer one

  const std::string second = rig.recipe("tool-git", "r2.bbb");
  const auto rebuild = rig.plan("tool-git", BuildKind::Rebuild);
  ASSERT_TRUE(rebuild.result.ok()) << rebuild.result.text;
  EXPECT_EQ(rebuild.build->commit, second);
  EXPECT_EQ(rebuild.review_kind, ReviewKind::Diff);
  EXPECT_EQ(rebuild.baseline, first);
  const auto files = rig.engine().reviewFiles(rebuild.build->id);
  ASSERT_TRUE(files.result.ok());
  const auto pkgbuild = std::ranges::find(files.files, "PKGBUILD", &ReviewFile::path);
  ASSERT_NE(pkgbuild, files.files.end());
  EXPECT_EQ(pkgbuild->change, "modified");
  const auto index = static_cast<std::size_t>(pkgbuild - files.files.begin());
  const auto diff = rig.engine().reviewText(rebuild.build->id, index, true);
  EXPECT_THAT(diff.text, HasSubstr("+pkgver=r2.bbb"));
  const auto full = rig.engine().reviewText(rebuild.build->id, index, false);
  EXPECT_THAT(full.text, HasSubstr("pkgver=r2.bbb"));

  EXPECT_EQ(rig.engine().start(rebuild.build->id).reason, BuildReason::NoApproval);
  EXPECT_TRUE(rig.processes->starts.empty());
  ASSERT_TRUE(rig.engine().approve(rebuild.build->id, second).ok());
  const auto started = rig.engine().start(rebuild.build->id);
  EXPECT_TRUE(started.ok()) << started.text;
  EXPECT_EQ(rig.processes->starts.size(), 1U);
  EXPECT_EQ(rig.plan("tool", BuildKind::Rebuild).result.reason, BuildReason::Busy);
}

// REQ-F-033.
TEST(BuildEnginePlanTest, AWaitingArtifactBlocksOnlyItsOwnPkgbase) {
  BuildEngineRig rig;
  rig.recipe("foo");
  rig.recipe("bar");
  BuildRecord waiting;
  waiting.id = buildIdOf(50);
  waiting.pkgbase = "foo";
  waiting.pkgname = "foo";
  waiting.state = BuildState::Ready;
  waiting.ended_at = 1;
  rig.keepWithArtifact(waiting);
  const auto blocked = rig.plan("foo");
  EXPECT_EQ(blocked.result.reason, BuildReason::ArtifactWaiting);
  EXPECT_FALSE(blocked.build.has_value());
  const auto other = rig.plan("bar");
  EXPECT_TRUE(other.result.ok()) << other.result.text;
  const auto second = rig.plan("foo");
  EXPECT_EQ(second.result.reason, BuildReason::Busy);
  EXPECT_EQ(rig.record(other.build->id)->state, BuildState::Reviewing);
}

// REQ-F-019.
TEST(BuildEnginePlanTest, ReviewListsInstallFilesFirstAndHashesBinaries) {
  BuildEngineRig rig;
  rig.aur.add("tool");
  const std::string binary("\x89PNG\r\n\x1a\n\0\0\0data", 16);
  rig.fixture.commit("tool", {
                                 {"PKGBUILD", GitFixture::pkgbuild("tool")},
                                 {".SRCINFO", GitFixture::srcinfo("tool")},
                                 {"foo.install", "post_install() { :; }\n"},
                                 {"z.patch", "--- a\n+++ b\n"},
                                 {"logo.png", binary},
                             });
  const auto reply = rig.plan("tool");
  ASSERT_TRUE(reply.result.ok());
  const auto files = rig.engine().reviewFiles(reply.build->id);
  ASSERT_TRUE(files.result.ok());
  std::vector<std::string> order;
  for (const auto& file : files.files) {
    order.push_back(file.path);
    EXPECT_EQ(file.change, "unchanged");
  }
  EXPECT_THAT(order, ElementsAre("foo.install", "PKGBUILD", ".SRCINFO", "logo.png", "z.patch"));
  const auto& logo = files.files[3];
  EXPECT_EQ(logo.kind, "binary");
  EXPECT_EQ(logo.size, binary.size());
  EXPECT_EQ(logo.sha256, BuildEngineRig::sha256(binary));
  EXPECT_EQ(rig.engine().reviewText(reply.build->id, 3, false).result.reason, BuildReason::NotText);
  EXPECT_EQ(rig.engine().reviewText(reply.build->id, 0, false).text, "post_install() { :; }\n");
  EXPECT_EQ(rig.engine().reviewText(reply.build->id, 0, true).result.reason, BuildReason::WrongState);
}

// aur-bulk-update T-014, T-015, REQ-F-008, REQ-F-016, REQ-F-017, REQ-F-031: a tagged plan.
TEST(BuildEnginePlanTest, ATaggedPlanParksItsMemberAndTheNextMemberOfTheBatchMayPlan) {
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.recipe("other");
  rig.installed->install("tool");
  rig.installed->install("other");
  const std::string batch = buildIdOf(900);
  std::optional<PlanReply> first;
  rig.engine().plan("tool", BuildKind::Update, [&](PlanReply reply) { first = std::move(reply); }, BatchTag{batch});
  ASSERT_TRUE(QTest::qWaitFor([&] { return first.has_value(); }, 30000));
  ASSERT_TRUE(first->result.ok()) << first->result.text;
  EXPECT_EQ(first->build->batch, batch);
  EXPECT_EQ(first->build->state, BuildState::Reviewing);
  EXPECT_TRUE(std::filesystem::exists(rig.work(first->build->id) / "repo"));

  // An untagged plan is still refused busy while the member reviews.
  EXPECT_EQ(rig.plan("other", BuildKind::Update).result.reason, BuildReason::Busy);
  // Another batch is refused too; the same batch may plan its next member.
  std::optional<PlanReply> foreign;
  rig.engine().plan(
      "other", BuildKind::Update, [&](PlanReply reply) { foreign = std::move(reply); }, BatchTag{buildIdOf(901)});
  ASSERT_TRUE(QTest::qWaitFor([&] { return foreign.has_value(); }, 30000));
  EXPECT_EQ(foreign->result.reason, BuildReason::Busy);
  std::optional<PlanReply> second;
  rig.engine().plan("other", BuildKind::Update, [&](PlanReply reply) { second = std::move(reply); }, BatchTag{batch});
  ASSERT_TRUE(QTest::qWaitFor([&] { return second.has_value(); }, 30000));
  ASSERT_TRUE(second->result.ok()) << second->result.text;

  // The parked member answers the review calls; no idle timer runs for it.
  const std::string build = first->build->id;
  EXPECT_TRUE(rig.engine().reviewPlan(build).result.ok());
  const auto files = rig.engine().reviewFiles(build);
  ASSERT_TRUE(files.result.ok());
  EXPECT_FALSE(files.files.empty());
  EXPECT_TRUE(rig.engine().reviewText(build, 0, false).result.ok());
  EXPECT_TRUE(rig.engine().approve(build, first->build->commit).ok());
  EXPECT_EQ(approvalFiles(rig), 1U);
  EXPECT_EQ(rig.store->latestApproval("tool")->commit, first->build->commit);
  EXPECT_EQ(rig.engine().buildTimeout(), std::nullopt);
}

TEST(BuildEnginePlanTest, ATaggedPlanKeepsEveryOtherRefusal) {
  BuildEngineRig rig;
  const std::string batch = buildIdOf(900);
  const auto tagged = [&](const std::string& name) {
    std::optional<PlanReply> reply;
    rig.engine().plan(name, BuildKind::Update, [&](PlanReply answer) { reply = std::move(answer); }, BatchTag{batch});
    EXPECT_TRUE(QTest::qWaitFor([&] { return reply.has_value(); }, 30000));
    return reply.value_or(PlanReply{});
  };
  rig.oracle->sync["vim"] = {.package = "vim", .repository = "extra"};
  EXPECT_EQ(tagged("vim").result.reason, BuildReason::InRepository);
  EXPECT_EQ(tagged("notinstalled").result.reason, BuildReason::NotForeign);
  rig.oracle->installed.erase("git");
  EXPECT_EQ(tagged("tool").result.reason, BuildReason::ToolchainMissing);
  rig.oracle->installed["git"] = {.package = "git", .repository = {}};
  rig.probe_failure =
      holonight_packages_build::SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}};
  EXPECT_EQ(tagged("tool").result.reason, BuildReason::SandboxUnavailable);
  rig.probe_failure.reset();

  rig.recipe("tool");
  rig.installed->install("tool");
  BuildRecord waiting;
  waiting.id = buildIdOf(50);
  waiting.pkgbase = "tool";
  waiting.pkgname = "tool";
  waiting.state = BuildState::Ready;
  rig.keepWithArtifact(waiting);
  EXPECT_EQ(tagged("tool").result.reason, BuildReason::ArtifactWaiting);
}

}  // namespace
}  // namespace holonight_packages_build_runner
