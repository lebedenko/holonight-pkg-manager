// install-provider-choice T-020..T-022: the ChoosingProvider state, the rounds of answers, and the totals request.

#include "fake_package_list_refresh.h"
#include "fake_transaction_service.h"
#include "holonight_packages_application/transaction_flow.h"

#include <gtest/gtest.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace holonight_packages_application;
using namespace holonight_packages_domain;
using holonight_packages_testing::FakePackageListRefresh;
using holonight_packages_testing::FakeTransactionService;
using Kind = NeedsDecisionChoice::Kind;
using Picks = std::vector<std::pair<std::string, std::string>>;

PlanRequest installOf(const std::string& name) { return PlanRequest{.action = PlanAction::Install, .names = {name}}; }

NeedsDecisionChoice provider(std::string subject, std::vector<std::string> candidates) {
  return NeedsDecisionChoice{
      .kind = Kind::Provider,
      .subject = std::move(subject),
      .candidates = std::move(candidates),
  };
}

NeedsDecisionChoice backend() {
  return provider("qt6-multimedia-backend", {"qt6-multimedia-ffmpeg", "qt6-multimedia-gstreamer"});
}

FakeTransactionService::PrepareReply needsDecision(std::vector<NeedsDecisionChoice> choices) {
  return std::unexpected(ServiceError{
      .kind = ServiceError::Kind::Refused,
      .failure =
          TransactionFailure{.code = TransactionErrorCode::NeedsDecision, .names = {}, .choices = std::move(choices)},
  });
}

ResolvedPlan onePackagePlan(const std::string& name = "okular") {
  ResolvedPlan plan;
  plan.changes.push_back(PlannedChange{.name = name, .kind = ChangeKind::Target, .new_version = "1-1"});
  return plan;
}

class TransactionFlowProviderTest : public testing::Test {
 public:
  TransactionFlowProviderTest() : flow(service, refresh) {
    service.setVersion(std::uint32_t{6});
    flow.setObserver([this] { ++notifications; });
  }

  // Answers the pending PreparePlan with the provider questions, then the probe with the scripted version.
  void askProviders(std::vector<NeedsDecisionChoice> choices) {
    ASSERT_TRUE(service.completePrepare(needsDecision(std::move(choices))));
    service.completeProbes();
  }
  void toChoosing() {
    ASSERT_TRUE(flow.request(installOf("okular")));
    askProviders({backend()});
    ASSERT_EQ(flow.state(), FlowState::ChoosingProvider);
  }
  [[nodiscard]] const PlanRequest& lastRequest() const { return service.calls().back().request; }

  FakeTransactionService service;
  FakePackageListRefresh refresh;
  TransactionFlow flow;
  int notifications = 0;
};

// ---- T-020: entering ChoosingProvider ----

TEST_F(TransactionFlowProviderTest, AllProviderChoicesWithVersionSixEnterChoosingProvider) {
  ASSERT_TRUE(flow.request(installOf("okular")));
  ASSERT_TRUE(service.completePrepare(needsDecision({backend()})));
  // The decision is held in Preparing until a probe that never starts the helper answers (REQ-F-013).
  EXPECT_EQ(flow.state(), FlowState::Preparing);
  ASSERT_EQ(service.probes(), std::vector<ProbeMode>{ProbeMode::NoAutoStart});
  service.completeProbes();
  EXPECT_EQ(flow.state(), FlowState::ChoosingProvider);
  ASSERT_EQ(flow.providerChoices().size(), 1U);
  EXPECT_EQ(flow.providerChoices().front(), backend());
  const auto actions = flow.actions();
  EXPECT_EQ(std::vector<FlowAction>(actions.begin(), actions.end()),
            (std::vector<FlowAction>{FlowAction::Continue, FlowAction::Cancel}));
  EXPECT_FALSE(flow.allowNewRequest());
  EXPECT_TRUE(flow.closable());
  EXPECT_EQ(flow.openDialogCount(), 1);
  EXPECT_FALSE(flow.failure().has_value());
  EXPECT_EQ(flow.closeRequested(), CloseDecision::AcceptNow);
}

TEST_F(TransactionFlowProviderTest, MixedChoiceIsRefused) {
  ASSERT_TRUE(flow.request(installOf("pipewire-jack")));
  const NeedsDecisionChoice conflict{
      .kind = Kind::Conflict,
      .subject = "pipewire-jack",
      .candidates = {"pipewire-jack", "jack2"},
  };
  ASSERT_TRUE(service.completePrepare(needsDecision({conflict, backend()})));
  EXPECT_EQ(flow.state(), FlowState::Refused);
  EXPECT_EQ(service.probeCalls(), 0U);  // no page, so no probe
  ASSERT_TRUE(flow.failure().has_value());
  EXPECT_EQ(flow.failure()->choices.size(), 2U);
}

TEST_F(TransactionFlowProviderTest, VersionFiveIsRefused) {
  service.setVersion(std::uint32_t{5});
  ASSERT_TRUE(flow.request(installOf("okular")));
  askProviders({backend()});
  EXPECT_EQ(flow.state(), FlowState::Refused);
  ASSERT_TRUE(flow.failure().has_value());
  EXPECT_EQ(flow.failure()->code, TransactionErrorCode::NeedsDecision);
  EXPECT_EQ(flow.failure()->choices, std::vector<NeedsDecisionChoice>{backend()});
}

TEST_F(TransactionFlowProviderTest, AFailedProbeIsRefused) {
  service.setVersion(std::unexpected(ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}}));
  ASSERT_TRUE(flow.request(installOf("okular")));
  askProviders({backend()});
  EXPECT_EQ(flow.state(), FlowState::Refused);
}

TEST_F(TransactionFlowProviderTest, BuildBatchAndUpgradeFlowsNeverEnterChoosingProvider) {
  // A build or batch plan (requestPlan) and a remove are refused at once, whatever the helper version.
  ASSERT_TRUE(flow.requestPlan(PlanRequest{.action = PlanAction::Install, .names = {"cmake", "ninja"}}));
  ASSERT_TRUE(service.completePrepare(needsDecision({backend()})));
  EXPECT_EQ(flow.state(), FlowState::Refused);
  flow.dismiss();
  ASSERT_TRUE(flow.requestUpgrade());
  ASSERT_TRUE(service.completePrepare(needsDecision({backend()})));
  EXPECT_EQ(flow.state(), FlowState::Refused);
  flow.dismiss();
  ASSERT_TRUE(flow.request(PlanRequest{.action = PlanAction::Remove, .names = {"okular"}}));
  ASSERT_TRUE(service.completePrepare(needsDecision({backend()})));
  EXPECT_EQ(flow.state(), FlowState::Refused);
  EXPECT_EQ(service.probeCalls(), 0U);
  for (const auto& call : service.calls()) {
    EXPECT_TRUE(call.request.providers.empty());
  }
}

TEST_F(TransactionFlowProviderTest, ABareDecisionWithoutChoicesIsRefused) {
  ASSERT_TRUE(flow.request(installOf("okular")));
  ASSERT_TRUE(service.completePrepare(needsDecision({})));
  EXPECT_EQ(flow.state(), FlowState::Refused);
  EXPECT_EQ(service.probeCalls(), 0U);
}

// ---- T-021: Continue, rounds, the limit, Cancel ----

TEST_F(TransactionFlowProviderTest, NestedRequestsCarryZeroOneAndTwoEntries) {
  ASSERT_TRUE(flow.request(installOf("tool")));
  askProviders({provider("editor", {"vi", "nano"}), provider("pager", {"less", "most"})});
  ASSERT_EQ(flow.providerChoices().size(), 1U);
  EXPECT_EQ(flow.providerChoices().front().subject, "editor");
  flow.chooseProviders({{"editor", "vi"}});
  askProviders({provider("pager", {"less", "most"})});
  flow.chooseProviders({{"pager", "most"}});
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-3", onePackagePlan("tool"))));
  EXPECT_EQ(flow.state(), FlowState::Previewed);
  ASSERT_EQ(service.prepareCalls(), 3U);
  const std::vector<std::map<std::string, std::string>> expected{
      {},
      {{"editor", "vi"}},
      {{"editor", "vi"}, {"pager", "most"}},
  };
  for (std::size_t index = 0; index < 3; ++index) {
    const PlanRequest& sent = service.calls().at(index).request;
    EXPECT_EQ(sent.action, PlanAction::Install);
    EXPECT_EQ(sent.names, std::vector<std::string>{"tool"});
    EXPECT_EQ(sent.providers, expected.at(index)) << "round " << index + 1;
  }
  EXPECT_EQ(flow.providerRounds(), 3);
}

TEST_F(TransactionFlowProviderTest, AlternativeSkipsTheSpeculativePager) {
  ASSERT_TRUE(flow.request(installOf("tool")));
  askProviders({provider("editor", {"nano", "vi"}), provider("pager", {"less", "most"})});
  flow.chooseProviders({{"editor", "vi"}});
  ASSERT_EQ(service.prepareCalls(), 2U);
  EXPECT_EQ(lastRequest().providers, (std::map<std::string, std::string>{{"editor", "vi"}}));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan", onePackagePlan("tool"))));
  EXPECT_EQ(flow.state(), FlowState::Previewed);
  EXPECT_EQ(service.executeCalls(), 0U);
}

TEST_F(TransactionFlowProviderTest, BusyAndContinueShareTheLimitAndDismissResetsIt) {
  toChoosing();
  flow.chooseProviders({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}});
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::Busy)));
  flow.tryAgain();
  askProviders({provider("pager", {"less", "most"})});
  flow.chooseProviders({{"pager", "less"}});
  for (int round = 4; round <= kMaxProviderRounds; ++round) {
    ASSERT_EQ(flow.providerRounds(), round);
    ASSERT_EQ(lastRequest().providers.size(), 2U);
    ASSERT_TRUE(service.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::Busy)));
    flow.tryAgain();
  }
  EXPECT_EQ(flow.state(), FlowState::Refused);
  EXPECT_EQ(std::vector<FlowAction>(flow.actions().begin(), flow.actions().end()), std::vector{FlowAction::Close});
  flow.chooseProviders({{"pager", "most"}});
  EXPECT_EQ(service.prepareCalls(), 8U);
  flow.dismiss();
  EXPECT_EQ(flow.providerRounds(), 0);
  ASSERT_TRUE(flow.request(installOf("new")));
  EXPECT_TRUE(lastRequest().providers.empty());
  EXPECT_EQ(flow.providerRounds(), 1);
}

TEST_F(TransactionFlowProviderTest, EighthPreviewCanBeConfirmedButExpiryCannotStartANinthPreparation) {
  ASSERT_TRUE(flow.request(installOf("tool")));
  for (int round = 1; round <= kMaxProviderRounds; ++round) {
    ASSERT_EQ(flow.providerRounds(), round);
    ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf(std::to_string(round), onePackagePlan())));
    flow.confirm();
    ASSERT_EQ(service.calls().back().plan_id, std::to_string(round));
    ASSERT_TRUE(service.completeExecute(ExecutionResult::failed(TransactionErrorCode::PlanExpired)));
    flow.tryAgain();
  }
  EXPECT_EQ(service.prepareCalls(), 8U);
  EXPECT_EQ(service.executeCalls(), 8U);
  EXPECT_EQ(std::vector<FlowAction>(flow.actions().begin(), flow.actions().end()), std::vector{FlowAction::Close});
}

TEST_F(TransactionFlowProviderTest, ANinthRoundIsNeverSent) {
  ASSERT_TRUE(flow.request(installOf("tool")));
  for (int round = 1; round < kMaxProviderRounds; ++round) {
    const std::string subject = "virtual-" + std::to_string(round);
    askProviders({provider(subject, {"a", "b"})});
    ASSERT_EQ(flow.state(), FlowState::ChoosingProvider) << "round " << round;
    flow.chooseProviders({{subject, "b"}});
  }
  ASSERT_EQ(service.prepareCalls(), static_cast<std::size_t>(kMaxProviderRounds));
  ASSERT_TRUE(service.completePrepare(needsDecision({provider("virtual-8", {"a", "b"})})));
  EXPECT_EQ(flow.state(), FlowState::Refused);
  EXPECT_EQ(service.prepareCalls(), 8U);
  EXPECT_EQ(service.executeCalls(), 0U);
  EXPECT_EQ(service.heldPrepare(), 0U);
}

TEST_F(TransactionFlowProviderTest, CancelSendsNothing) {
  toChoosing();
  const auto calls = service.calls().size();
  flow.dismiss();
  EXPECT_EQ(flow.state(), FlowState::Idle);
  EXPECT_EQ(service.calls().size(), calls);  // no Cancel: NeedsDecision created no plan (REQ-F-019)
  EXPECT_EQ(service.cancelCalls(), 0U);
  // A new install starts again at round 1 without answers.
  ASSERT_TRUE(flow.request(installOf("okular")));
  EXPECT_TRUE(lastRequest().providers.empty());
  EXPECT_EQ(flow.providerRounds(), 1);
}

TEST_F(TransactionFlowProviderTest, InvalidPicksAreIgnored) {
  toChoosing();
  flow.chooseProviders({});
  flow.chooseProviders({{"qt6-multimedia-backend", "qt6-multimedia-other"}});
  flow.chooseProviders({{"another-subject", "qt6-multimedia-ffmpeg"}});
  EXPECT_EQ(flow.state(), FlowState::ChoosingProvider);
  EXPECT_EQ(service.prepareCalls(), 1U);
}

TEST_F(TransactionFlowProviderTest, ExecuteOnlyAfterConfirmWithTheLastPlanId) {
  toChoosing();
  flow.chooseProviders({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}});
  EXPECT_EQ(flow.state(), FlowState::Preparing);
  EXPECT_EQ(lastRequest().providers.at("qt6-multimedia-backend"), "qt6-multimedia-gstreamer");
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-2", onePackagePlan())));
  EXPECT_EQ(flow.state(), FlowState::Previewed);
  EXPECT_EQ(service.executeCalls(), 0U);
  flow.confirm();
  ASSERT_EQ(service.executeCalls(), 1U);
  EXPECT_EQ(service.calls().back().plan_id, "plan-2");
}

TEST_F(TransactionFlowProviderTest, TryAgainAfterBusyKeepsTheAnswersAndCountsTheRetry) {
  toChoosing();
  flow.chooseProviders({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}});
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::Busy)));
  ASSERT_EQ(flow.state(), FlowState::Refused);
  flow.tryAgain();
  EXPECT_EQ(lastRequest().providers.size(), 1U);
  EXPECT_EQ(flow.providerRounds(), 3);
}

// ---- T-022: totals ----

TEST_F(TransactionFlowProviderTest, TotalsAreRequestedOnceForInstallRemoveAndLocal) {
  ASSERT_TRUE(flow.request(installOf("okular")));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-i", onePackagePlan())));
  EXPECT_EQ(service.totalsRequests(), std::vector<std::string>{"plan-i"});
  ASSERT_TRUE(service.completeTotals(PlanTotals{.download_bytes = 1024, .installed_size_change = 2048}));
  ASSERT_TRUE(flow.totals().has_value());
  EXPECT_EQ(flow.totals()->installed_size_change, 2048);
  flow.dismiss();

  ASSERT_TRUE(flow.request(PlanRequest{.action = PlanAction::Remove, .names = {"okular"}}));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-r", onePackagePlan())));
  EXPECT_FALSE(flow.totals().has_value());  // the previous plan's totals are gone
  flow.dismiss();

  PlanRequest local{.action = PlanAction::InstallLocal, .names = {"tool"}};
  local.local = LocalInstall{.build = "b", .packages = {LocalPackage{.name = "tool"}}};
  ASSERT_TRUE(flow.requestPlan(local));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-l", onePackagePlan("tool"))));
  EXPECT_EQ(service.totalsRequests(), (std::vector<std::string>{"plan-i", "plan-r", "plan-l"}));
}

TEST_F(TransactionFlowProviderTest, TotalsAreNeverRequestedForAnUpgrade) {
  ASSERT_TRUE(flow.requestUpgrade());
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-u", onePackagePlan())));
  ASSERT_EQ(flow.state(), FlowState::Previewed);
  EXPECT_TRUE(service.totalsRequests().empty());
}

TEST_F(TransactionFlowProviderTest, LateTotalsAfterConfirmOrNewRequestAreDropped) {
  ASSERT_TRUE(flow.request(installOf("okular")));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-1", onePackagePlan())));
  flow.confirm();
  ASSERT_EQ(flow.state(), FlowState::Authorizing);
  const int before = notifications;
  ASSERT_TRUE(service.completeTotals(PlanTotals{.download_bytes = 1, .installed_size_change = 1}));
  EXPECT_FALSE(flow.totals().has_value());
  EXPECT_EQ(notifications, before);
  EXPECT_EQ(flow.state(), FlowState::Authorizing);

  ASSERT_TRUE(service.completeExecute(ExecutionResult::cancelled()));
  flow.dismiss();
  ASSERT_TRUE(flow.request(installOf("other")));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-2", onePackagePlan("other"))));
  flow.dismiss();  // Previewed -> Idle; the reply for plan-2 arrives afterwards
  ASSERT_TRUE(flow.request(installOf("third")));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-3", onePackagePlan("third"))));
  ASSERT_TRUE(service.completeTotals(PlanTotals{.download_bytes = 7, .installed_size_change = 7}));  // plan-2's
  EXPECT_FALSE(flow.totals().has_value());
  ASSERT_TRUE(service.completeTotals(PlanTotals{.download_bytes = 9, .installed_size_change = 9}));  // plan-3's
  ASSERT_TRUE(flow.totals().has_value());
  EXPECT_EQ(flow.totals()->download_bytes, 9U);
}

TEST_F(TransactionFlowProviderTest, TotalsErrorLeavesTotalsEmpty) {
  ASSERT_TRUE(flow.request(installOf("okular")));
  ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-1", onePackagePlan())));
  const auto actions = flow.actions();
  ASSERT_TRUE(service.completeTotals(
      std::unexpected(FakeTransactionService::refusalError(TransactionErrorCode::PlanNotFound))));
  EXPECT_FALSE(flow.totals().has_value());
  EXPECT_EQ(flow.state(), FlowState::Previewed);
  EXPECT_EQ(std::vector<FlowAction>(flow.actions().begin(), flow.actions().end()),
            std::vector<FlowAction>(actions.begin(), actions.end()));
  flow.confirm();
  EXPECT_EQ(service.executeCalls(), 1U);
}

}  // namespace
