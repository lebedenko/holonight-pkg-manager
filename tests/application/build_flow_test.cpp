// aur-build-workflow T-042, T-043 (DESIGN 5.7): the GUI's build flow against a scripted Builds client and a recording
// helper port. No D-Bus and no Qt.
#include "holonight_packages_application/build_flow.h"

#include "fake_builds_client.h"

#include <functional>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace holonight_packages_application {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildOutput;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::FileDescriptor;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::PipelineFailure;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlanRequest;
using holonight_packages_testing::FakeBuildsClient;
using State = BuildFlow::State;
using Notice = BuildFlow::Notice;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

const std::string kBuild(32, 'a');
const std::string kCommit(40, 'c');
constexpr const char* kNotice = "AUR packages are user-written build recipes.";

class FakeHelperPlans final : public HelperPlans {
 public:
  struct Call {
    PlanRequest request;
    HelperPlanPurpose purpose;
    std::function<void(HelperPlanEnd)> done;
  };

  bool requestPlan(const PlanRequest& request, HelperPlanPurpose purpose,
                   std::function<void(HelperPlanEnd)> done) override {
    calls.push_back({.request = request, .purpose = purpose, .done = std::move(done)});
    return true;
  }
  [[nodiscard]] bool localInstallAvailable() const override { return local_install; }

  [[nodiscard]] bool localInstallUnsupported() const override { return !local_install; }
  void probeLocalInstall(std::weak_ptr<void> attempt,
                         holonight_packages_domain::TransactionService::VersionDone done) override {
    probe_attempt = std::move(attempt);
    probe_done = std::move(done);
  }
  void completeProbe() {
    ASSERT_FALSE(probe_attempt.expired());
    auto done = std::move(probe_done);
    done(local_install ? 4U : 3U);
  }

  std::weak_ptr<void> probe_attempt;
  holonight_packages_domain::TransactionService::VersionDone probe_done;

  // Ends the last requested plan.
  void finish(HelperPlanEnd end) {
    ASSERT_FALSE(calls.empty());
    auto done = calls.back().done;
    done(end);
  }
  [[nodiscard]] std::size_t count(HelperPlanPurpose purpose) const {
    return static_cast<std::size_t>(std::ranges::count(calls, purpose, &Call::purpose));
  }

  std::vector<Call> calls;
  bool local_install = true;
};

BuildPlanReply planOk(std::vector<std::string> missing_official = {}) {
  BuildPlanReply reply;
  reply.summary.id = kBuild;
  reply.summary.pkgbase = "tool";
  reply.summary.pkgname = "tool";
  reply.summary.state = BuildState::Reviewing;
  reply.summary.commit = kCommit;
  reply.missing_official = std::move(missing_official);
  return reply;
}

BuildOutput output(const std::string& name, bool preselected, bool installed = false) {
  return {
      .pkgname = name,
      .version = "1.0-1",
      .arch = "x86_64",
      .kind = holonight_packages_domain::OutputKind::Regular,
      .preselected = preselected,
      .installed = installed,
      .size = 10,
  };
}

holonight_packages_domain::BuiltFileHandle handle(const std::string& name) {
  return {
      .pkgname = name,
      .pkgbase = "tool",
      .version = "1.0-1",
      .arch = "x86_64",
      .sha256 = std::string(64, 'f'),
      .descriptor = std::make_shared<const FileDescriptor>(),
  };
}

class BuildFlowTest : public ::testing::Test {
 protected:
  BuildFlowTest() {
    flow.setObserver([this] { states.push_back(flow.state()); });
  }

  // begin() up to the review, with an installed toolchain.
  void review(BuildPlanReply planned = planOk(), BuildKind intent = BuildKind::Install) {
    client.plan_replies.emplace_back(std::move(planned));
    client.review_files_replies.emplace_back(holonight_packages_domain::BuildReviewFilesReply{
        .result = {},
        .files = {{.path = "PKGBUILD", .kind = "text"}},
    });
    ASSERT_TRUE(flow.begin("tool", intent));
    client.deliver();
    ASSERT_EQ(flow.state(), State::Notice);
    flow.continueAfterNotice();
    client.deliver();
    ASSERT_EQ(flow.state(), State::Reviewing);
  }

  // Through approval and start to ready, with `outputs`.
  void ready(std::vector<BuildOutput> outputs, BuildKind intent = BuildKind::Install) {
    review(planOk(), intent);
    flow.approve();
    client.deliver();
    ASSERT_EQ(flow.state(), State::Building);
    client.artifacts_replies.emplace_back(
        holonight_packages_domain::BuildArtifactsReply{.result = {}, .outputs = std::move(outputs)});
    client.emitState({.build = kBuild, .state = BuildState::Ready, .reason = {}, .reason_text = {}});
    client.deliver();
    ASSERT_EQ(flow.state(), State::Ready);
  }

  FakeBuildsClient client;
  FakeHelperPlans helper;
  BuildFlow flow{client, helper, [] { return std::string(kNotice); }};
  std::vector<State> states;
};

// T-042, REQ-F-024.
TEST_F(BuildFlowTest, ToolchainOfferComesBeforeTheNotice) {
  client.toolchain_replies.emplace_back(std::vector<std::string>{"git", "make"});
  ASSERT_TRUE(flow.begin("tool", BuildKind::Install));
  client.deliver();
  EXPECT_EQ(flow.state(), State::ToolchainOffer);
  EXPECT_THAT(flow.toolchainMissing(), ElementsAre("git", "make"));
  EXPECT_TRUE(flow.trustNotice().empty());
  EXPECT_THAT(client.calls, ElementsAre("CheckToolchain"));

  flow.installToolchain();
  ASSERT_EQ(helper.calls.size(), 1U);
  EXPECT_EQ(helper.calls[0].purpose, HelperPlanPurpose::Toolchain);
  EXPECT_EQ(helper.calls[0].request.action, PlanAction::Install);
  EXPECT_EQ(helper.calls[0].request.reason, InstallReason::Explicit);  // never removed by the cleanup
  EXPECT_THAT(helper.calls[0].request.names, ElementsAre("git", "make"));
  helper.finish(HelperPlanEnd::Succeeded);
  client.deliver();  // the second CheckToolchain answers [] (the default)
  EXPECT_EQ(flow.state(), State::Notice);
  EXPECT_EQ(flow.trustNotice(), kNotice);
  EXPECT_THAT(client.calls, ElementsAre("CheckToolchain", "CheckToolchain"));
}

TEST_F(BuildFlowTest, ADismissedToolchainOfferEndsTheFlow) {
  client.toolchain_replies.emplace_back(std::vector<std::string>{"git"});
  ASSERT_TRUE(flow.begin("tool", BuildKind::Install));
  client.deliver();
  flow.installToolchain();
  helper.finish(HelperPlanEnd::Dismissed);
  EXPECT_EQ(flow.state(), State::Idle);
  EXPECT_EQ(client.callsStartingWith("Plan"), 0U);
}

// REQ-F-022.
TEST_F(BuildFlowTest, NoticeComesBeforePlanAndReview) {
  client.plan_replies.emplace_back(planOk());
  ASSERT_TRUE(flow.begin("tool", BuildKind::Install));
  client.deliver();
  EXPECT_EQ(flow.state(), State::Notice);
  EXPECT_EQ(flow.trustNotice(), kNotice);
  EXPECT_EQ(client.callsStartingWith("Plan"), 0U);
  flow.continueAfterNotice();
  EXPECT_EQ(flow.state(), State::Planning);
  client.deliver();
  EXPECT_EQ(flow.state(), State::Reviewing);
  EXPECT_THAT(client.calls, ElementsAre("CheckToolchain", "Plan tool install", "GetReviewFiles " + kBuild));
}

TEST_F(BuildFlowTest, ARefusalShowsTheServiceText) {
  BuildPlanReply refused;
  refused.result = {.reason = BuildReason::InRepository, .text = "\"tool\" is in an official repository (extra)"};
  client.plan_replies.emplace_back(refused);
  ASSERT_TRUE(flow.begin("tool", BuildKind::Install));
  client.deliver();
  flow.continueAfterNotice();
  client.deliver();
  EXPECT_EQ(flow.state(), State::Refused);
  EXPECT_EQ(flow.result().text, "\"tool\" is in an official repository (extra)");
  flow.close();
  EXPECT_EQ(flow.state(), State::Idle);
  EXPECT_EQ(client.callsStartingWith("Cancel"), 0U);
}

// REQ-F-021.
TEST_F(BuildFlowTest, ClosingTheReviewCallsCancelAndApprovesNothing) {
  review();
  flow.loadReviewText(0, false);
  client.deliver();
  flow.cancel();
  client.deliver();
  EXPECT_EQ(client.callsStartingWith("Approve"), 0U);
  EXPECT_EQ(client.callsStartingWith("Cancel " + kBuild), 1U);
  EXPECT_EQ(client.callsStartingWith("Start"), 0U);
  EXPECT_EQ(flow.state(), State::Cancelled);
  EXPECT_THAT(helper.calls, IsEmpty());
}

TEST_F(BuildFlowTest, ARefusedCancelKeepsTheBuildActive) {
  review();
  flow.approve();
  client.deliver();
  ASSERT_EQ(flow.state(), State::Building);
  client.cancel_replies.emplace_back(holonight_packages_domain::BuildResult{
      .reason = BuildReason::SandboxUnavailable,
      .text = "Could not confirm that the build stopped",
  });
  flow.cancel();
  client.deliver();
  EXPECT_EQ(flow.state(), State::Building);
  EXPECT_EQ(flow.notice(), Notice::CancelFailed);
}

// T-043, REQ-F-011.
TEST_F(BuildFlowTest, PlanAIsOfferedOnlyAfterApproval) {
  review(planOk({"cmake", "ninja"}));
  EXPECT_THAT(helper.calls, IsEmpty());
  flow.approve();
  EXPECT_THAT(helper.calls, IsEmpty());  // not before Approve answered
  client.deliver();
  EXPECT_EQ(flow.state(), State::InstallingDependencies);
  ASSERT_EQ(helper.calls.size(), 1U);
  EXPECT_EQ(helper.calls[0].purpose, HelperPlanPurpose::Dependencies);
  EXPECT_THAT(helper.calls[0].request.names, ElementsAre("cmake", "ninja"));
  EXPECT_EQ(helper.calls[0].request.reason, InstallReason::Dependency);
  EXPECT_EQ(client.callsStartingWith("Start"), 0U);
  helper.finish(HelperPlanEnd::Succeeded);
  client.deliver();
  EXPECT_EQ(client.callsStartingWith("Start " + kBuild), 1U);
  EXPECT_EQ(flow.state(), State::Building);
}

TEST_F(BuildFlowTest, AFailedPlanADoesNotStartTheUnit) {
  review(planOk({"cmake"}));
  flow.approve();
  client.deliver();
  helper.finish(HelperPlanEnd::Failed);
  client.deliver();
  EXPECT_EQ(client.callsStartingWith("Start"), 0U);
  EXPECT_EQ(client.callsStartingWith("Cancel " + kBuild), 1U);
  EXPECT_EQ(flow.state(), State::Failed);
  EXPECT_EQ(flow.notice(), Notice::DependenciesFailed);
}

TEST_F(BuildFlowTest, NoPlanAWhenEverythingIsInstalled) {
  review(planOk({}));
  flow.approve();
  client.deliver();
  EXPECT_THAT(helper.calls, IsEmpty());
  EXPECT_EQ(client.callsStartingWith("Start " + kBuild), 1U);
  EXPECT_EQ(flow.state(), State::Building);
  EXPECT_EQ(client.callsStartingWith("Attach " + kBuild + " 0"), 1U);
}

// REQ-F-054.
TEST_F(BuildFlowTest, CancellingTheSelectionMakesZeroHelperCalls) {
  ready({output("tool", true)});
  flow.chooseInstall();
  EXPECT_EQ(flow.state(), State::ConfirmingInstall);
  flow.cancelSelection();
  EXPECT_EQ(flow.state(), State::Ready);
  EXPECT_THAT(helper.calls, IsEmpty());
  EXPECT_EQ(client.callsStartingWith("BeginInstall"), 0U);
  EXPECT_EQ(client.callsStartingWith("Discard"), 0U);
}

// REQ-F-044.
TEST_F(BuildFlowTest, NoRemoveCallBeforeTheConfirmation) {
  review();
  flow.approve();
  client.deliver();
  client.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  client.emitState({
      .build = kBuild,
      .state = BuildState::Failed,
      .reason = BuildReason::BuildFailed,
      .reason_text = "The build failed",
  });
  client.deliver();
  EXPECT_EQ(flow.state(), State::Cleanup);
  EXPECT_THAT(flow.cleanupNames(), ElementsAre("cmake"));
  EXPECT_THAT(helper.calls, IsEmpty());
  flow.removeBuildOnly();
  ASSERT_EQ(helper.calls.size(), 1U);
  EXPECT_EQ(helper.calls[0].purpose, HelperPlanPurpose::Cleanup);
  EXPECT_EQ(helper.calls[0].request.action, PlanAction::Remove);
  EXPECT_THAT(helper.calls[0].request.names, ElementsAre("cmake"));
  helper.finish(HelperPlanEnd::Succeeded);
  EXPECT_EQ(client.callsStartingWith("DismissCleanup " + kBuild), 1U);
  EXPECT_EQ(flow.state(), State::Failed);
  EXPECT_EQ(flow.result().text, "The build failed");
}

// REQ-F-058.
TEST_F(BuildFlowTest, BusyKeepsTheArtifactAndSendsNoSecondExecute) {
  ready({output("tool", true)});
  client.begin_install_replies.emplace_back(
      holonight_packages_domain::BuildBeginInstallReply{.result = {}, .files = {handle("tool")}});
  flow.chooseInstall();
  flow.install();
  helper.completeProbe();
  client.deliver();
  ASSERT_EQ(helper.count(HelperPlanPurpose::LocalInstall), 1U);
  helper.finish(HelperPlanEnd::Busy);
  client.deliver();
  EXPECT_EQ(flow.state(), State::Ready);
  EXPECT_EQ(flow.notice(), Notice::HelperBusy);
  EXPECT_EQ(client.callsStartingWith("EndInstall " + kBuild + " busy"), 1U);
  EXPECT_EQ(client.callsStartingWith("Discard"), 0U);
  EXPECT_EQ(helper.count(HelperPlanPurpose::LocalInstall), 1U);  // no automatic retry
}

// REQ-F-057.
TEST_F(BuildFlowTest, NotAuthorizedKeepsTheArtifact) {
  ready({output("tool", true)});
  client.begin_install_replies.emplace_back(
      holonight_packages_domain::BuildBeginInstallReply{.result = {}, .files = {handle("tool")}});
  flow.chooseInstall();
  flow.install();
  helper.completeProbe();
  client.deliver();
  helper.finish(HelperPlanEnd::NotAuthorized);
  client.deliver();
  EXPECT_EQ(flow.state(), State::Ready);
  EXPECT_EQ(flow.notice(), Notice::NotAuthorized);
  EXPECT_EQ(client.callsStartingWith("EndInstall " + kBuild + " not_authorized"), 1U);
}

// REQ-F-067.
TEST_F(BuildFlowTest, AnOlderHelperRecordsZeroPlanBCalls) {
  helper.local_install = false;
  ready({output("tool", true)});
  EXPECT_EQ(flow.notice(), Notice::OlderHelper);
  EXPECT_FALSE(flow.installAvailable());
  flow.chooseInstall();
  flow.install();
  client.deliver();
  EXPECT_EQ(helper.count(HelperPlanPurpose::LocalInstall), 0U);
  EXPECT_EQ(client.callsStartingWith("BeginInstall"), 0U);
}

// REQ-C-005, D-10.
TEST_F(BuildFlowTest, AnOlderHelperKeepsPlanAAndRepositoryInstallsWorking) {
  helper.local_install = false;
  review(planOk({"cmake"}));
  flow.approve();
  client.deliver();
  EXPECT_EQ(flow.notice(), Notice::DependenciesExplicit);
  ASSERT_EQ(helper.calls.size(), 1U);
  EXPECT_EQ(helper.calls[0].request.action, PlanAction::Install);
  EXPECT_EQ(helper.calls[0].request.reason, InstallReason::Explicit);  // no option for an older helper
  helper.finish(HelperPlanEnd::Succeeded);
  client.deliver();
  EXPECT_EQ(flow.state(), State::Building);
}

// REQ-F-041.
TEST_F(BuildFlowTest, PlanBHoldsOnlyTheSelectedFiles) {
  ready({output("tool", true), output("tool-docs", false)});
  EXPECT_THAT(flow.selected(), ElementsAre("tool"));
  flow.chooseInstall();
  flow.setSelected("tool-docs", true);
  flow.setSelected("tool", false);
  flow.setSelected("other", true);  // not an output: ignored
  client.begin_install_replies.emplace_back(
      holonight_packages_domain::BuildBeginInstallReply{.result = {}, .files = {handle("tool"), handle("tool-docs")}});
  flow.install();
  helper.completeProbe();
  client.deliver();
  EXPECT_EQ(client.callsStartingWith("BeginInstall " + kBuild + " tool-docs"), 1U);
  ASSERT_EQ(helper.calls.size(), 1U);
  const PlanRequest& request = helper.calls[0].request;
  EXPECT_EQ(request.action, PlanAction::InstallLocal);
  EXPECT_THAT(request.names, ElementsAre("tool-docs"));
  ASSERT_TRUE(request.local.has_value());
  EXPECT_EQ(request.local->build, kBuild);
  ASSERT_EQ(request.local->packages.size(), 1U);
  EXPECT_EQ(request.local->packages[0].name, "tool-docs");
  EXPECT_NE(request.local->packages[0].descriptor, nullptr);
  EXPECT_TRUE(request.local->packages[0].staged.empty());
  helper.finish(HelperPlanEnd::Succeeded);
  client.deliver();
  EXPECT_EQ(client.callsStartingWith("EndInstall " + kBuild + " installed"), 1U);
  EXPECT_EQ(flow.state(), State::Installed);
}

TEST_F(BuildFlowTest, AnUpdatePreselectsTheInstalledSiblings) {
  ready({output("tool", true), output("tool-libs", false, true), output("tool-docs", false)}, BuildKind::Update);
  EXPECT_THAT(flow.selected(), ElementsAre("tool", "tool-libs"));
}

// REQ-NF-002.
TEST_F(BuildFlowTest, ATimeoutIsUnknownNotFailed) {
  ready({output("tool", true)});
  client.begin_install_replies.emplace_back(
      holonight_packages_domain::BuildBeginInstallReply{.result = {}, .files = {handle("tool")}});
  flow.chooseInstall();
  flow.install();
  helper.completeProbe();
  client.deliver();
  helper.finish(HelperPlanEnd::Unknown);
  client.deliver();
  EXPECT_EQ(flow.state(), State::Ready);
  EXPECT_TRUE(flow.outcomeUnknown());
  EXPECT_FALSE(flow.retryAllowed());
  flow.chooseInstall();
  EXPECT_EQ(flow.state(), State::Ready);
  flow.setHelperIdle(true);
  EXPECT_TRUE(flow.retryAllowed());
  EXPECT_EQ(client.callsStartingWith("EndInstall " + kBuild + " unknown"), 1U);

  // A Builds call that times out is unknown too.
  FakeBuildsClient other;
  FakeHelperPlans plans;
  BuildFlow timed(other, plans, [] { return std::string(); });
  other.toolchain_replies.emplace_back(std::unexpected(PipelineFailure::Timeout));
  ASSERT_TRUE(timed.begin("tool", BuildKind::Install));
  other.deliver();
  EXPECT_EQ(timed.state(), State::Unknown);
}

TEST_F(BuildFlowTest, ReviewTextIgnoresAnOlderReplyAndAllowsRetryAfterServiceFailure) {
  review();
  using Reply = holonight_packages_domain::BuildReviewTextReply;
  client.review_text_replies.emplace_back(Reply{.result = {}, .text = "old"});
  client.review_text_replies.emplace_back(
      Reply{.result = {.reason = holonight_packages_domain::BuildReason::WrongState}});
  flow.loadReviewText(0, true);
  flow.loadReviewText(0, false);
  EXPECT_TRUE(flow.reviewTextLoading());
  EXPECT_FALSE(flow.canApprove());
  client.deliverLatest();
  ASSERT_TRUE(flow.reviewTextFailed());
  client.deliver();
  EXPECT_FALSE(flow.reviewText());
  EXPECT_TRUE(flow.reviewTextFailed());
  EXPECT_FALSE(flow.canApprove());

  client.review_text_replies.emplace_back(Reply{.result = {}, .text = "retried"});
  flow.loadReviewText(0, false);
  client.deliver();
  ASSERT_TRUE(flow.reviewText());
  EXPECT_EQ(flow.reviewText()->text, "retried");
  EXPECT_TRUE(flow.canApprove());
}

TEST_F(BuildFlowTest, ReattachRestoresReviewMetadataBeforeRequestingFiles) {
  auto planned = planOk({"cmake"});
  planned.review_kind = holonight_packages_domain::ReviewKind::Diff;
  planned.baseline = std::string(40, 'b');
  client.list_replies.emplace_back(std::vector{planned.summary});
  client.review_plan_replies.emplace_back(planned);
  flow.reattach();
  client.deliver();

  EXPECT_EQ(flow.state(), State::Reviewing);
  EXPECT_EQ(flow.planned(), planned);
  EXPECT_THAT(client.calls, ElementsAre("ListBuilds", "GetReviewPlan " + kBuild, "GetReviewFiles " + kBuild));
}

TEST_F(BuildFlowTest, ReattachOffersCompletedLogWithoutOpeningTheResult) {
  auto completed = planOk().summary;
  completed.state = BuildState::Installed;
  client.list_replies.emplace_back(std::vector{completed});
  client.attach_replies.emplace_back(holonight_packages_domain::BuildAttachReply{
      .result = {},
      .next_seq = 1,
      .lines = {{.sequence = 1, .text = "done"}},
  });
  flow.reattach();
  client.deliver();
  EXPECT_EQ(flow.state(), State::Idle);
  ASSERT_TRUE(flow.retained());
  EXPECT_EQ(flow.retained()->id, completed.id);
  flow.openRetained();
  EXPECT_EQ(flow.state(), State::Installed);
}

// REQ-F-038.
TEST_F(BuildFlowTest, ReattachTakesOverABuildingBuildAndFillsTheLog) {
  holonight_packages_domain::BuildSummary running;
  running.id = kBuild;
  running.pkgname = "tool";
  running.state = BuildState::Building;
  auto waiting = running;
  waiting.id = std::string(32, 'b');
  waiting.state = BuildState::Ready;
  client.list_replies.emplace_back(std::vector{waiting, running});
  std::vector<std::uint64_t> refills;
  flow.setLogObserver(
      {}, [&](const holonight_packages_domain::BuildAttachReply& reply) { refills.push_back(reply.next_seq); });
  client.attach_replies.emplace_back(holonight_packages_domain::BuildAttachReply{.next_seq = 12});
  flow.reattach();
  client.deliver();
  EXPECT_EQ(flow.state(), State::Building);
  EXPECT_EQ(flow.pkgname(), "tool");
  EXPECT_THAT(refills, ElementsAre(12U));
  EXPECT_TRUE(flow.active());
}

}  // namespace
}  // namespace holonight_packages_application
