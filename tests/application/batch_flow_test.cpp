// aur-bulk-update T-036..T-038 (DESIGN 5.4): the GUI's batch flow against scripted Batches and Builds clients and a
// recording helper port. No D-Bus and no Qt.
#include "holonight_packages_application/batch_flow.h"

#include "fake_batches_client.h"
#include "fake_builds_client.h"
#include "fake_helper_plans.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace holonight_packages_application {
namespace {

using holonight_packages_domain::BatchBeginReply;
using holonight_packages_domain::BatchContinueReply;
using holonight_packages_domain::BatchGetReply;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuiltFileHandle;
using holonight_packages_domain::FileDescriptor;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::MemberSummary;
using holonight_packages_domain::MissingDependency;
using holonight_packages_domain::NeedsDecisionChoice;
using holonight_packages_domain::PipelineFailure;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;
using holonight_packages_testing::FakeBatchesClient;
using holonight_packages_testing::FakeBuildsClient;
using holonight_packages_testing::FakeHelperPlans;
using State = BatchFlow::State;
using Notice = BatchFlow::Notice;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

const std::string kBatch(32, 'b');
const std::string kCommit(40, 'c');
constexpr const char* kNotice = "AUR packages are user-written build recipes.";

std::string buildOf(const std::string& pkgbase) { return std::string(31, 'a') + pkgbase.front(); }

MemberSummary member(const std::string& pkgbase, MemberState state, std::vector<std::string> pkgnames = {}) {
  if (pkgnames.empty()) {
    pkgnames = {pkgbase};
  }
  return {
      .pkgbase = pkgbase,
      .pkgnames = std::move(pkgnames),
      .build = buildOf(pkgbase),
      .state = state,
      .reason = state == MemberState::Refused ? BuildReason::BatchDependency : BuildReason::None,
      .reason_text = state == MemberState::Refused ? "needs bar >= 2" : "",
      .installed_version = "0.9-1",
      .new_version = "1.0-1",
  };
}

BatchSummary batchOf(BatchState state, std::vector<MemberSummary> members, std::string current = {}) {
  return {
      .id = kBatch,
      .state = state,
      .reason = BuildReason::None,
      .reason_text = {},
      .current = std::move(current),
      .created_at = 1,
      .ended_at = 0,
      .members = std::move(members),
      .build_only = {},
  };
}

BuildPlanReply planOf(const std::string& pkgbase, std::vector<std::string> missing = {}) {
  BuildPlanReply reply;
  reply.summary.id = buildOf(pkgbase);
  reply.summary.pkgbase = reply.summary.pkgname = pkgbase;
  reply.summary.commit = kCommit;
  reply.missing_official = std::move(missing);
  return reply;
}

BuiltFileHandle handle(const std::string& name, const std::string& pkgbase) {
  return {
      .pkgname = name,
      .pkgbase = pkgbase,
      .version = "1.0-1",
      .arch = "x86_64",
      .sha256 = std::string(64, 'f'),
      .descriptor = std::make_shared<const FileDescriptor>(),
  };
}

class BatchFlowTest : public ::testing::Test {
 protected:
  BatchFlowTest() {
    flow.setObserver([this] { states.push_back(flow.state()); });
  }

  // Delivers the replies of both clients, and the replies they cause, until none is left.
  void deliver() {
    while (batches.pending() > 0 || builds.pending() > 0) {
      batches.deliver();
      builds.deliver();
    }
  }

  // The checklist and Begin; `toolchain` is what Begin reports missing.
  void begun(const std::vector<MemberSummary>& members, std::vector<std::string> toolchain = {}) {
    batches.begin_replies.emplace_back(
        BatchBeginReply{.result = {}, .batch = kBatch, .toolchain_missing = std::move(toolchain)});
    batches.get_replies.emplace_back(BatchGetReply{.result = {}, .batch = batchOf(BatchState::Created, members)});
    ASSERT_TRUE(flow.open());
    deliver();
    ASSERT_EQ(flow.state(), State::Checklist);
    std::vector<std::string> pkgbases;
    pkgbases.reserve(members.size());
    for (const auto& entry : members) {
      pkgbases.push_back(entry.pkgbase);
    }
    flow.start(pkgbases);
    deliver();
  }

  // Through the notice and the pre-checks to the review of the first pending member.
  void reviewing(const std::vector<MemberSummary>& members) {
    begun(members);
    ASSERT_EQ(flow.state(), State::Notice);
    batches.get_replies.emplace_back(BatchGetReply{.result = {}, .batch = batchOf(BatchState::Planning, members)});
    flow.continueAfterNotice();
    deliver();
    ASSERT_EQ(flow.state(), State::Preparing);
    for (const auto& entry : members) {
      if (entry.state == MemberState::Pending) {
        queueReview(entry.pkgbase);
      }
    }
    batches.emitBatch(batchOf(BatchState::Reviewing, members));
    deliveryForReview();
    ASSERT_EQ(flow.state(), State::Reviewing);
  }

  void queueReview(const std::string& pkgbase, std::vector<std::string> missing = {}) {
    builds.review_plan_replies.emplace_back(planOf(pkgbase, std::move(missing)));
    builds.review_files_replies.emplace_back(holonight_packages_domain::BuildReviewFilesReply{
        .result = {},
        .files = {{.path = "PKGBUILD", .kind = "text"}},
    });
  }
  void deliveryForReview() { deliver(); }

  // Approves every pending member in turn; the reviews were queued by reviewing().
  void approveAll() {
    while (flow.state() == State::Reviewing) {
      ASSERT_TRUE(flow.canApprove());
      flow.approve();
      deliver();
    }
  }

  // A batch whose builds ended, adopted by a reattach.
  void built(std::vector<MemberSummary> members) {
    batches.list_replies.emplace_back(std::vector{batchOf(BatchState::Built, std::move(members))});
    flow.reattach();
    deliver();
    ASSERT_EQ(flow.state(), State::Built);
  }

  // install() up to the helper plan of the built files.
  void installing(std::vector<BuiltFileHandle> files) {
    helper.version = 5;
    batches.begin_install_replies.emplace_back(BuildBeginInstallReply{.result = {}, .files = std::move(files)});
    flow.install();
    helper.completeProbe();
    deliver();
    ASSERT_EQ(flow.state(), State::Installing);
  }

  FakeBatchesClient batches;
  FakeBuildsClient builds;
  FakeHelperPlans helper;
  BatchFlow flow{batches, builds, helper, [] { return std::string(kNotice); }};
  std::vector<State> states;
};

// ---- T-035: the port contract ----

// BatchPipelinePort: a reply never arrives inside the call, so a flow's state is settled before its callback runs.
TEST_F(BatchFlowTest, TheFakePortNeverAnswersInsideTheCall) {
  bool answered = false;
  batches.list([&](auto) { answered = true; });
  batches.cancel(kBatch, [&](auto) { answered = true; });
  EXPECT_FALSE(answered);
  EXPECT_EQ(batches.pending(), 2U);
  batches.deliver();
  EXPECT_TRUE(answered);
  ASSERT_TRUE(flow.open());
  EXPECT_EQ(flow.state(), State::LoadingCandidates);  // not yet the checklist
}

// ---- T-036: toolchain offer, notice, review, decisions and summary ----

TEST_F(BatchFlowTest, TheChecklistComesFromListCandidatesAndARefusalStaysOnIt) {
  batches.begin_replies.emplace_back(BatchBeginReply{
      .result = {.reason = BuildReason::BatchTooLarge, .text = "A batch holds at most 16 packages"},
      .batch = {},
      .toolchain_missing = {},
  });
  ASSERT_TRUE(flow.open());
  EXPECT_EQ(flow.state(), State::LoadingCandidates);
  deliver();
  ASSERT_EQ(flow.state(), State::Checklist);
  flow.start({"one"});
  deliver();
  EXPECT_EQ(flow.state(), State::Checklist);
  EXPECT_EQ(flow.notice(), Notice::Refused);
  EXPECT_EQ(flow.result().text, "A batch holds at most 16 packages");
  EXPECT_THAT(batches.calls, ElementsAre("ListCandidates", "Begin one"));
}

TEST_F(BatchFlowTest, OneToolchainOfferBeforeTheFirstReview) {
  const std::vector members{member("one", MemberState::Pending), member("two", MemberState::Pending)};
  begun(members, {"git"});
  ASSERT_EQ(flow.state(), State::ToolchainOffer);
  EXPECT_THAT(flow.toolchainMissing(), ElementsAre("git"));
  flow.installToolchain();
  ASSERT_EQ(helper.calls.size(), 1U);
  EXPECT_EQ(helper.calls[0].purpose, HelperPlanPurpose::Toolchain);
  EXPECT_EQ(helper.calls[0].request.reason, InstallReason::Explicit);
  helper.finish(HelperPlanEnd::Succeeded);
  ASSERT_EQ(flow.state(), State::Notice);
  EXPECT_EQ(flow.trustNotice(), kNotice);  // REQ-F-023: before the first review
  EXPECT_EQ(builds.callsStartingWith("GetReview"), 0U);
  flow.continueAfterNotice();
  deliver();
  queueReview("one");
  batches.emitBatch(batchOf(BatchState::Reviewing, members));
  deliver();
  ASSERT_EQ(flow.state(), State::Reviewing);
  EXPECT_EQ(helper.count(HelperPlanPurpose::Toolchain), 1U);
}

TEST_F(BatchFlowTest, ADeniedToolchainPlanEndsTheBatchWithZeroReviews) {
  begun({member("one", MemberState::Pending)}, {"git", "fakeroot"});
  flow.installToolchain();
  helper.finish(HelperPlanEnd::NotAuthorized);
  deliver();
  EXPECT_EQ(flow.state(), State::Ended);
  EXPECT_EQ(flow.notice(), Notice::ToolchainFailed);
  EXPECT_EQ(batches.callsStartingWith("End " + kBatch + " toolchain_failed"), 1U);
  EXPECT_EQ(batches.callsStartingWith("Plan"), 0U);
  EXPECT_EQ(builds.callsStartingWith("GetReview"), 0U);
}

TEST_F(BatchFlowTest, ADeclinedToolchainEndsTheBatchAsDeclined) {
  begun({member("one", MemberState::Pending)}, {"git"});
  flow.close();
  deliver();
  EXPECT_EQ(batches.callsStartingWith("End " + kBatch + " toolchain_declined"), 1U);
  EXPECT_EQ(flow.state(), State::Ended);
  EXPECT_TRUE(helper.calls.empty());
}

TEST_F(BatchFlowTest, TwoMembersAndMissingGitRecordOneToolchainPlan) {
  begun({member("one", MemberState::Pending), member("two", MemberState::Pending)}, {"git"});
  flow.installToolchain();
  flow.installToolchain();  // the dialog is open: one plan only
  ASSERT_EQ(helper.count(HelperPlanPurpose::Toolchain), 1U);
  EXPECT_THAT(helper.calls.front().request.names, ElementsAre("git"));
}

TEST_F(BatchFlowTest, OneDropMakesTheNextCounterOneOfTwo) {
  reviewing({
      member("one", MemberState::Pending),
      member("two", MemberState::Pending),
      member("three", MemberState::Pending),
  });
  ASSERT_NE(flow.reviewed(), nullptr);
  EXPECT_EQ(flow.reviewed()->pkgbase, "one");
  EXPECT_EQ(flow.reviewPosition(), 1U);
  EXPECT_EQ(flow.reviewCount(), 3U);
  flow.drop();
  deliver();
  ASSERT_EQ(flow.reviewed()->pkgbase, "two");
  EXPECT_EQ(flow.reviewPosition(), 1U);
  EXPECT_EQ(flow.reviewCount(), 2U);
  EXPECT_EQ(batches.callsStartingWith("Decide " + kBatch + " one drop"), 1U);
  flow.approve();
  deliver();
  ASSERT_EQ(flow.reviewed()->pkgbase, "three");
  EXPECT_EQ(flow.reviewPosition(), 2U);
  EXPECT_EQ(flow.reviewCount(), 2U);
}

TEST_F(BatchFlowTest, ARefusedMemberIsNotCountedNorReviewed) {
  reviewing({member("foo", MemberState::Refused), member("bar", MemberState::Pending)});
  EXPECT_EQ(flow.reviewed()->pkgbase, "bar");
  EXPECT_EQ(flow.reviewPosition(), 1U);
  EXPECT_EQ(flow.reviewCount(), 1U);
  flow.back();  // nothing before the first reviewable member
  EXPECT_EQ(flow.reviewed()->pkgbase, "bar");
}

TEST_F(BatchFlowTest, ApproveSendsTheReviewedCommitAndBackShowsThePresentState) {
  reviewing({member("one", MemberState::Pending), member("two", MemberState::Pending)});
  EXPECT_THAT(builds.calls, ElementsAre("GetReviewPlan " + buildOf("one"), "GetReviewFiles " + buildOf("one")));
  flow.approve();
  deliver();
  EXPECT_EQ(batches.callsStartingWith("Decide " + kBatch + " one approve " + kCommit), 1U);
  ASSERT_EQ(flow.reviewed()->pkgbase, "two");
  queueReview("one");
  flow.back();
  deliver();
  ASSERT_EQ(flow.reviewed()->pkgbase, "one");
  EXPECT_EQ(flow.reviewed()->state, MemberState::Approved);  // REQ-F-019
  EXPECT_EQ(builds.callsStartingWith("GetReviewPlan " + buildOf("one")), 2U);
  flow.next();
  deliver();
  EXPECT_EQ(flow.reviewed()->pkgbase, "two");
}

TEST_F(BatchFlowTest, ApproveWaitsForTheReviewAndAFailedTextBlocksIt) {
  reviewing({member("one", MemberState::Pending)});
  builds.review_text_replies.emplace_back(std::unexpected(PipelineFailure::BadResponse));
  flow.loadReviewText(0, false);
  EXPECT_FALSE(flow.canApprove());  // loading
  deliver();
  EXPECT_TRUE(flow.reviewTextFailed());
  EXPECT_FALSE(flow.canApprove());
  flow.approve();
  EXPECT_EQ(batches.callsStartingWith("Decide"), 0U);
}

TEST_F(BatchFlowTest, TheSummaryFollowsTheLastDecisionAndBackReturnsToTheReview) {
  reviewing(
      {member("one", MemberState::Pending), member("two", MemberState::Pending), member("foo", MemberState::Refused)});
  flow.approve();
  deliver();
  flow.drop();
  deliver();
  ASSERT_EQ(flow.state(), State::Summary);
  ASSERT_EQ(flow.batch().members.size(), 3U);
  EXPECT_EQ(flow.batch().members[0].state, MemberState::Approved);
  EXPECT_EQ(flow.batch().members[1].state, MemberState::Dropped);
  EXPECT_EQ(flow.batch().members[2].state, MemberState::Refused);
  queueReview("two");
  flow.back();
  deliver();
  ASSERT_EQ(flow.state(), State::Reviewing);
  EXPECT_EQ(flow.reviewed()->pkgbase, "two");
}

// ---- T-037: plan (a), builds, skip, cancel and reattach ----

TEST_F(BatchFlowTest, NoPlanABeforeTheLastApproval) {
  reviewing({member("one", MemberState::Pending), member("two", MemberState::Pending)});
  flow.approve();
  deliver();
  EXPECT_EQ(helper.count(HelperPlanPurpose::Dependencies), 0U);
  flow.approve();
  deliver();
  ASSERT_EQ(flow.state(), State::Summary);
  EXPECT_EQ(helper.count(HelperPlanPurpose::Dependencies), 0U);
  batches.continue_replies.emplace_back(BatchContinueReply{
      .result = {},
      .missing = {MissingDependency{.name = "libfoo", .members = {"one", "two"}}},
  });
  flow.continueAfterSummary();
  deliver();
  ASSERT_EQ(flow.state(), State::InstallingDependencies);
  ASSERT_EQ(helper.count(HelperPlanPurpose::Dependencies), 1U);
  EXPECT_THAT(helper.calls.back().request.names, ElementsAre("libfoo"));  // REQ-F-024: once
  EXPECT_EQ(helper.calls.back().request.reason, InstallReason::Dependency);
  ASSERT_EQ(flow.missing().size(), 1U);
  EXPECT_THAT(flow.missing()[0].members, ElementsAre("one", "two"));  // REQ-F-025
  batches.get_replies.emplace_back(BatchGetReply{
      .result = {},
      .batch = batchOf(BatchState::Building,
                       {member("one", MemberState::Building), member("two", MemberState::Approved)}, "one"),
  });
  helper.finish(HelperPlanEnd::Succeeded);
  deliver();
  EXPECT_EQ(batches.callsStartingWith("StartBuilds " + kBatch), 1U);
  EXPECT_EQ(flow.state(), State::Building);
  EXPECT_EQ(builds.callsStartingWith("Attach " + buildOf("one") + " 0"), 1U);
}

class PlanAEndTest : public BatchFlowTest, public ::testing::WithParamInterface<HelperPlanEnd> {};

TEST_P(PlanAEndTest, ANotSucceededPlanAEndsTheBatchAndKeepsApprovals) {
  reviewing({member("one", MemberState::Pending)});
  flow.approve();
  deliver();
  batches.continue_replies.emplace_back(BatchContinueReply{
      .result = {},
      .missing = {MissingDependency{.name = "cmake", .members = {"one"}}},
  });
  flow.continueAfterSummary();
  deliver();
  helper.finish(GetParam(), TransactionFailure{.code = TransactionErrorCode::TransactionFailed, .names = {}});
  deliver();
  EXPECT_EQ(flow.state(), State::Ended);
  EXPECT_EQ(flow.notice(), Notice::DependenciesFailed);
  EXPECT_EQ(batches.callsStartingWith("StartBuilds"), 0U);
  EXPECT_EQ(batches.callsStartingWith("End " + kBatch + " dependencies_failed"), 1U);
  EXPECT_EQ(batches.callsStartingWith("Discard"), 0U);  // nothing undoes an approval
}

INSTANTIATE_TEST_SUITE_P(DeniedAndFailed, PlanAEndTest,
                         ::testing::Values(HelperPlanEnd::NotAuthorized, HelperPlanEnd::Failed,
                                           HelperPlanEnd::Refused));

// install-provider-choice T-027 (REQ-C-001): a provider question ends plan (a) of a batch like any refusal.
TEST_F(BatchFlowTest, ProviderOnlyNeedsDecisionIsRefusedWithoutProviders) {
  reviewing({member("one", MemberState::Pending)});
  flow.approve();
  deliver();
  batches.continue_replies.emplace_back(BatchContinueReply{
      .result = {},
      .missing = {MissingDependency{.name = "cmake", .members = {"one"}}},
  });
  flow.continueAfterSummary();
  deliver();
  helper.finish(HelperPlanEnd::Refused, TransactionFailure{
                                            .code = TransactionErrorCode::NeedsDecision,
                                            .names = {},
                                            .choices =
                                                {
                                                    {
                                                        .kind = NeedsDecisionChoice::Kind::Provider,
                                                        .subject = "cmake-backend",
                                                        .candidates = {"a", "b"},
                                                    },
                                                },
                                        });
  deliver();
  EXPECT_EQ(flow.state(), State::Ended);
  EXPECT_EQ(flow.notice(), Notice::DependenciesFailed);
  EXPECT_EQ(batches.callsStartingWith("StartBuilds"), 0U);
  ASSERT_FALSE(helper.calls.empty());
  for (const auto& call : helper.calls) {
    EXPECT_TRUE(call.request.providers.empty());
  }
}

TEST_F(BatchFlowTest, ADeclinedPlanAEndsTheBatchAsDeclined) {
  reviewing({member("one", MemberState::Pending)});
  flow.approve();
  deliver();
  batches.continue_replies.emplace_back(
      BatchContinueReply{.result = {}, .missing = {MissingDependency{.name = "cmake", .members = {"one"}}}});
  flow.continueAfterSummary();
  deliver();
  helper.finish(HelperPlanEnd::Dismissed);
  deliver();
  EXPECT_EQ(batches.callsStartingWith("End " + kBatch + " dependencies_declined"), 1U);
  EXPECT_EQ(flow.state(), State::Ended);
}

TEST_F(BatchFlowTest, NothingMissingMakesNoPlanACall) {
  reviewing({member("one", MemberState::Pending)});
  flow.approve();
  deliver();
  batches.get_replies.emplace_back(BatchGetReply{
      .result = {},
      .batch = batchOf(BatchState::Building, {member("one", MemberState::Building)}, "one"),
  });
  flow.continueAfterSummary();
  deliver();
  EXPECT_EQ(helper.count(HelperPlanPurpose::Dependencies), 0U);
  EXPECT_EQ(batches.callsStartingWith("StartBuilds"), 0U);  // the service starts them (REQ-F-027)
  EXPECT_EQ(flow.state(), State::Building);
}

TEST_F(BatchFlowTest, ReattachTakesTheOpenBatchAndAttachesToCurrentFromZero) {
  batches.list_replies.emplace_back(std::vector{
      batchOf(BatchState::Building,
              {
                  member("one", MemberState::Built),
                  member("two", MemberState::Building),
                  member("three", MemberState::Approved),
              },
              "two"),
  });
  flow.reattach();
  deliver();
  EXPECT_EQ(flow.state(), State::Building);
  EXPECT_EQ(flow.attachedBuild(), buildOf("two"));
  EXPECT_EQ(builds.callsStartingWith("Attach " + buildOf("two") + " 0"), 1U);
  std::vector<std::string> lines;
  flow.setLogObserver([&](const holonight_packages_domain::BuildLogLine& line) { lines.push_back(line.text); }, {});
  builds.emitLine({.build = buildOf("one"), .line = {.sequence = 1, .text = "old"}});
  builds.emitLine({.build = buildOf("two"), .line = {.sequence = 1, .text = "compiling"}});
  EXPECT_THAT(lines, ElementsAre("compiling"));
  // The next member builds: the log follows it.
  batches.emitBatch(batchOf(
      BatchState::Building,
      {member("one", MemberState::Built), member("two", MemberState::Built), member("three", MemberState::Building)},
      "three"));
  EXPECT_EQ(builds.callsStartingWith("Attach " + buildOf("three") + " 0"), 1U);
}

TEST_F(BatchFlowTest, AReattachIgnoresAnEndedBatchItDidNotFollow) {
  batches.list_replies.emplace_back(std::vector{batchOf(BatchState::Ended, {member("one", MemberState::Installed)})});
  flow.reattach();
  deliver();
  EXPECT_EQ(flow.state(), State::Idle);
}

TEST_F(BatchFlowTest, TheCancelRequestIsSentOnlyAfterThePagesConfirmation) {
  built({member("one", MemberState::Built)});  // a batch to have an id
  batches.list_replies.emplace_back(std::vector{
      batchOf(BatchState::Building, {member("one", MemberState::Building), member("two", MemberState::Approved)},
              "one"),
  });
  flow.reattach();
  deliver();
  ASSERT_EQ(flow.state(), State::Building);
  flow.requestCancel();
  EXPECT_TRUE(flow.cancelPending());
  EXPECT_EQ(batches.callsStartingWith("Cancel"), 0U);
  flow.keepBuilding();
  flow.confirmCancel();  // no confirmation shown: nothing
  EXPECT_EQ(batches.callsStartingWith("Cancel"), 0U);
  flow.requestCancel();
  batches.get_replies.emplace_back(BatchGetReply{
      .result = {},
      .batch = batchOf(BatchState::Built, {member("one", MemberState::Built), member("two", MemberState::Cancelled)}),
  });
  flow.confirmCancel();
  deliver();
  EXPECT_EQ(batches.callsStartingWith("Cancel " + kBatch), 1U);
  EXPECT_EQ(flow.state(), State::Built);
  EXPECT_THAT(flow.checked(), ElementsAre("one"));
}

TEST_F(BatchFlowTest, SkipAsksTheServiceForTheCurrentMember) {
  batches.list_replies.emplace_back(std::vector{
      batchOf(BatchState::Building, {member("one", MemberState::Building)}, "one"),
  });
  flow.reattach();
  deliver();
  flow.skip();
  deliver();
  EXPECT_EQ(batches.callsStartingWith("Skip " + kBatch), 1U);
}

// ---- T-038: install, rejection, outcomes and cleanup ----

TEST_F(BatchFlowTest, OneInstallPlanWithThreeFiles) {
  built({member("one", MemberState::Built), member("two", MemberState::Built, {"two", "two-libs"})});
  EXPECT_THAT(flow.checked(), ElementsAre("one", "two"));
  installing({handle("one", "one"), handle("two", "two"), handle("two-libs", "two")});
  EXPECT_EQ(batches.callsStartingWith("BeginInstall " + kBatch + " one two"), 1U);
  ASSERT_EQ(helper.count(HelperPlanPurpose::LocalInstall), 1U);
  const auto& request = helper.calls.back().request;
  EXPECT_EQ(request.action, PlanAction::InstallLocal);
  EXPECT_THAT(request.names, ElementsAre("one", "two", "two-libs"));
  ASSERT_TRUE(request.local.has_value());
  EXPECT_EQ(request.local->build, kBatch);
  EXPECT_EQ(request.local->packages.size(), 3U);
}

TEST_F(BatchFlowTest, AnUncheckedMemberIsNotAskedFor) {
  built({member("one", MemberState::Built), member("two", MemberState::Built)});
  flow.setChecked("two", false);
  installing({handle("one", "one")});
  EXPECT_EQ(batches.callsStartingWith("BeginInstall " + kBatch + " one"), 1U);
  EXPECT_EQ(batches.callsStartingWith("BeginInstall " + kBatch + " one two"), 0U);
}

TEST_F(BatchFlowTest, ARejectionNamingAMemberFlagsItAndReturnsToBuilt) {
  built({member("one", MemberState::Built), member("two", MemberState::Built, {"two", "two-libs"})});
  installing({handle("one", "one"), handle("two", "two"), handle("two-libs", "two")});
  helper.finish(HelperPlanEnd::Refused,
                TransactionFailure{.code = TransactionErrorCode::FileConflicts, .names = {"two-libs"}, .choices = {}});
  deliver();
  EXPECT_EQ(batches.callsStartingWith("EndInstall " + kBatch + " refused"), 1U);
  EXPECT_EQ(flow.state(), State::Built);
  EXPECT_EQ(flow.notice(), Notice::InstallRejected);
  EXPECT_THAT(flow.flagged(), ElementsAre("two"));
  EXPECT_THAT(flow.flaggedNames(), ElementsAre("two-libs"));
  EXPECT_FALSE(flow.installEnabled());
  flow.uncheckFlagged();
  EXPECT_THAT(flow.checked(), ElementsAre("one"));
  EXPECT_TRUE(flow.installEnabled());
  installing({handle("one", "one")});
  EXPECT_EQ(batches.callsStartingWith("BeginInstall " + kBatch + " one"), 2U);
}

TEST_F(BatchFlowTest, AFailureThatNamesNoMemberIsAFailedInstall) {
  built({member("one", MemberState::Built)});
  installing({handle("one", "one")});
  helper.finish(HelperPlanEnd::Failed,
                TransactionFailure{.code = TransactionErrorCode::FileConflicts, .names = {"other"}, .choices = {}});
  deliver();
  EXPECT_EQ(batches.callsStartingWith("EndInstall " + kBatch + " failed"), 1U);
  EXPECT_EQ(flow.state(), State::Ended);
}

TEST_F(BatchFlowTest, AnOlderHelperDisablesTheInstall) {
  built({member("one", MemberState::Built)});
  helper.version = 4;
  flow.install();
  helper.completeProbe();
  EXPECT_EQ(flow.state(), State::Built);
  EXPECT_EQ(flow.notice(), Notice::OlderHelper);
  EXPECT_TRUE(flow.helperTooOld());
  EXPECT_FALSE(flow.installEnabled());
  EXPECT_EQ(batches.callsStartingWith("BeginInstall"), 0U);
}

struct OutcomeCase {
  HelperPlanEnd end;
  const char* sent;
  State state;
  Notice notice;
};

class InstallOutcomeTest : public BatchFlowTest, public ::testing::WithParamInterface<OutcomeCase> {};

TEST_P(InstallOutcomeTest, EachHelperOutcomeMapsToItsEndInstall) {
  built({member("one", MemberState::Built)});
  installing({handle("one", "one")});
  helper.finish(GetParam().end);
  deliver();
  EXPECT_EQ(batches.callsStartingWith("EndInstall " + kBatch + " " + GetParam().sent), 1U);
  EXPECT_EQ(batches.callsStartingWith("EndInstall"), 1U);
  EXPECT_EQ(flow.state() == State::Cleanup ? State::Ended : flow.state(), GetParam().state);
  EXPECT_EQ(flow.notice(), GetParam().notice);
}

INSTANTIATE_TEST_SUITE_P(
    Design54, InstallOutcomeTest,
    ::testing::Values(OutcomeCase{HelperPlanEnd::Succeeded, "installed", State::Ended, Notice::None},
                      OutcomeCase{HelperPlanEnd::Dismissed, "dismissed", State::Built, Notice::InstallDismissed},
                      OutcomeCase{HelperPlanEnd::Busy, "busy", State::Built, Notice::HelperBusy},
                      OutcomeCase{HelperPlanEnd::NotAuthorized, "not_authorized", State::Ended, Notice::NotAuthorized},
                      OutcomeCase{HelperPlanEnd::Failed, "failed", State::Ended, Notice::InstallFailed},
                      OutcomeCase{HelperPlanEnd::HelperUnavailable, "failed", State::Ended, Notice::InstallFailed},
                      OutcomeCase{HelperPlanEnd::Unknown, "unknown", State::Ended, Notice::OutcomeUnknown}));

TEST_F(BatchFlowTest, NoRemoveCallBeforeTheConfirmation) {
  built({member("one", MemberState::Built)});
  installing({handle("one", "one")});
  batches.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  helper.finish(HelperPlanEnd::Succeeded);
  deliver();
  ASSERT_EQ(flow.state(), State::Cleanup);
  EXPECT_THAT(flow.cleanupNames(), ElementsAre("cmake"));
  EXPECT_EQ(helper.count(HelperPlanPurpose::Cleanup), 0U);
  flow.removeBuildOnly();
  ASSERT_EQ(helper.count(HelperPlanPurpose::Cleanup), 1U);
  EXPECT_EQ(helper.calls.back().request.action, PlanAction::Remove);
  EXPECT_THAT(helper.calls.back().request.names, ElementsAre("cmake"));
  helper.finish(HelperPlanEnd::Succeeded);
  deliver();
  EXPECT_EQ(batches.callsStartingWith("DismissCleanup " + kBatch), 1U);
  EXPECT_EQ(flow.state(), State::Ended);
  flow.close();
  EXPECT_EQ(flow.state(), State::Idle);
}

TEST_F(BatchFlowTest, DiscardEndsTheBatchAndOffersTheCleanup) {
  built({member("one", MemberState::Built)});
  batches.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  flow.discard();
  deliver();
  EXPECT_EQ(batches.callsStartingWith("Discard " + kBatch), 1U);
  EXPECT_EQ(flow.state(), State::Cleanup);
  flow.dismissCleanup();
  EXPECT_EQ(flow.state(), State::Ended);
  EXPECT_EQ(helper.count(HelperPlanPurpose::Cleanup), 0U);
}

TEST_F(BatchFlowTest, ATimeoutIsAnUnknownOutcome) {
  batches.candidate_replies.emplace_back(std::unexpected(PipelineFailure::Timeout));
  ASSERT_TRUE(flow.open());
  deliver();
  EXPECT_EQ(flow.state(), State::Unknown);
  flow.close();
  EXPECT_EQ(flow.state(), State::Idle);
}

TEST_F(BatchFlowTest, ClosingTheReviewCancelsTheBatch) {
  reviewing({member("one", MemberState::Pending)});
  batches.get_replies.emplace_back(BatchGetReply{
      .result = {},
      .batch = batchOf(BatchState::Ended, {member("one", MemberState::Cancelled)}),
  });
  flow.close();
  deliver();
  EXPECT_EQ(batches.callsStartingWith("Cancel " + kBatch), 1U);
  EXPECT_EQ(batches.callsStartingWith("Decide"), 0U);
  EXPECT_EQ(flow.state(), State::Ended);
}

TEST_F(BatchFlowTest, MissingFromListFetchesResultOrClearsProgress) {
  batches.list_replies.emplace_back(
      std::vector{batchOf(BatchState::Building, {member("one", MemberState::Building)}, "one")});
  flow.reattach();
  deliver();
  batches.get_replies.emplace_back(
      BatchGetReply{.result = {}, .batch = batchOf(BatchState::Ended, {member("one", MemberState::Failed)})});
  flow.reattach();
  deliver();
  EXPECT_EQ(flow.state(), State::Ended);
  EXPECT_TRUE(flow.attachedBuild().empty());
  EXPECT_EQ(flow.batch().members.front().state, MemberState::Failed);
  flow.close();
  built({member("one", MemberState::Built)});
  flow.reattach();
  deliver();
  EXPECT_FALSE(flow.active());
  EXPECT_EQ(flow.notice(), Notice::Unavailable);
}

TEST_F(BatchFlowTest, LatestRecoveryRestoresDecisions) {
  batches.list_replies.emplace_back(std::vector{batchOf(BatchState::Building, {})});
  flow.reattach();
  batches.list_replies.emplace_back(std::vector{
      batchOf(BatchState::Reviewing, {member("one", MemberState::Approved), member("two", MemberState::Dropped)}),
  });
  flow.reattach();
  deliver();
  EXPECT_EQ(flow.state(), State::Summary);
  EXPECT_EQ(batches.callsStartingWith("Decide"), 0U);
  EXPECT_THAT(builds.calls, IsEmpty());
}

TEST_F(BatchFlowTest, RechecksEachDistinctCleanupInListOrder) {
  auto first = batchOf(BatchState::Ended, {});
  first.build_only = {"old"};
  auto second = first;
  second.id = std::string(32, 'c');
  auto third = first;
  third.id = std::string(32, 'd');
  batches.list_replies.emplace_back(std::vector{first, second, second, third});
  batches.cleanup_replies.emplace_back(std::vector<std::string>{});
  batches.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  batches.cleanup_replies.emplace_back(std::vector<std::string>{"make"});
  flow.reattach();
  deliver();
  EXPECT_EQ(flow.batch().id, second.id);
  EXPECT_THAT(flow.cleanupNames(), ElementsAre("cmake"));
  flow.dismissCleanup();
  deliver();
  EXPECT_EQ(flow.batch().id, third.id);
  EXPECT_THAT(flow.cleanupNames(), ElementsAre("make"));
  EXPECT_THAT(helper.calls, IsEmpty());
}

TEST_F(BatchFlowTest, RejectedCleanupCanRetryAndOldCompletionCannotReleaseNewPlan) {
  built({member("one", MemberState::Built)});
  batches.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  flow.discard();
  deliver();
  helper.refuse_requests = true;
  flow.removeBuildOnly();
  EXPECT_EQ(flow.state(), State::Cleanup);
  EXPECT_EQ(flow.notice(), Notice::HelperBusy);
  helper.refuse_requests = false;
  flow.removeBuildOnly();
  flow.removeBuildOnly();
  ASSERT_EQ(helper.calls.size(), 1U);
  auto stale = helper.calls.front().done;
  flow.close();
  begun({member("one", MemberState::Queued)}, {"git"});
  flow.installToolchain();
  stale(HelperPlanEnd::Succeeded);
  flow.installToolchain();
  EXPECT_EQ(helper.count(HelperPlanPurpose::Toolchain), 1U);
  EXPECT_EQ(flow.state(), State::ToolchainOffer);
}

TEST_F(BatchFlowTest, RejectedToolchainDoesNotBlockTheNextBatch) {
  helper.refuse_requests = true;
  begun({member("one", MemberState::Queued)}, {"git"});
  flow.installToolchain();
  deliver();
  EXPECT_EQ(flow.notice(), Notice::ToolchainFailed);
  flow.close();
  helper.refuse_requests = false;
  begun({member("one", MemberState::Queued)}, {"git"});
  flow.installToolchain();
  EXPECT_EQ(helper.count(HelperPlanPurpose::Toolchain), 1U);
}

TEST_F(BatchFlowTest, RejectedLocalPlanReturnsToSelectionAndCanRetry) {
  built({member("one", MemberState::Built)});
  helper.refuse_requests = true;
  helper.version = 5;
  batches.begin_install_replies.emplace_back(BuildBeginInstallReply{.result = {}, .files = {handle("one", "one")}});
  flow.install();
  helper.completeProbe();
  deliver();
  EXPECT_EQ(flow.state(), State::Built);
  EXPECT_EQ(flow.notice(), Notice::HelperBusy);
  helper.refuse_requests = false;
  installing({handle("one", "one")});
  EXPECT_EQ(helper.calls.size(), 1U);
}

TEST_F(BatchFlowTest, RejectedDependencyPlanEndsWithoutStartingBuilds) {
  reviewing({member("one", MemberState::Pending)});
  approveAll();
  batches.continue_replies.emplace_back(
      BatchContinueReply{.result = {}, .missing = {MissingDependency{.name = "cmake", .members = {"one"}}}});
  helper.refuse_requests = true;
  flow.continueAfterSummary();
  deliver();
  EXPECT_EQ(flow.notice(), Notice::DependenciesFailed);
  EXPECT_EQ(batches.callsStartingWith("StartBuilds"), 0U);
  EXPECT_EQ(batches.callsStartingWith("End " + kBatch + " dependencies_failed"), 1U);
}
}  // namespace
}  // namespace holonight_packages_application
