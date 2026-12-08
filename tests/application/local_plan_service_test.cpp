#include "fake_authorizer.h"
#include "fake_caller_identity.h"
#include "fake_clock.h"
#include "fake_plan_id_generator.h"
#include "fake_transaction_engine.h"
#include "holonight_packages_application/plan_service.h"
#include "manual_work_runner.h"
#include "recording_terminator.h"

#include <fcntl.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <unistd.h>
#include <vector>

namespace holonight_packages_application {
namespace {

using holonight_packages_domain::ChangeKind;
using holonight_packages_domain::ExecutionResult;
using holonight_packages_domain::LocalPackage;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlannedChange;
using holonight_packages_domain::PlanRequest;
using holonight_packages_domain::ResolvedPlan;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;
using holonight_packages_testing::FakeAuthorizer;
using holonight_packages_testing::FakeCallerIdentity;
using holonight_packages_testing::FakeClock;
using holonight_packages_testing::FakePlanIdGenerator;
using holonight_packages_testing::FakeTransactionEngine;
using holonight_packages_testing::ManualWorkRunner;
using holonight_packages_testing::RecordingTerminator;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kBuild = "0123456789abcdef0123456789abcdef";

// Records what it was asked to stage and discard; stages into a fixed fake root.
class FakeStager final : public LocalPackageStager {
 public:
  std::optional<TransactionFailure> refuse;
  std::vector<int> descriptorsSeen;
  std::vector<std::filesystem::path> discarded;
  int calls = 0;

  std::expected<StagedPackages, TransactionFailure> stage(std::vector<StageInput> inputs) override {
    ++calls;
    for (const StageInput& input : inputs) {
      descriptorsSeen.push_back(input.descriptor.get());
    }
    if (refuse) {
      return std::unexpected(*refuse);
    }
    StagedPackages staged{.root = "/state/local-x", .files = {}};
    for (std::size_t index = 0; index < inputs.size(); ++index) {
      staged.files.push_back(StagedFile{
          .path = staged.root / (std::to_string(index) + ".pkg"),
          .sha256 = std::string(64, 'a'),
          .size = 1,
      });
    }
    return staged;
  }
  void discard(const std::filesystem::path& root) noexcept override { discarded.push_back(root); }
};

LocalPackage package(std::string name) {
  return LocalPackage{
      .name = std::move(name),
      .base = "tool",
      .version = "1.0-1",
      .arch = "x86_64",
      .sha256 = std::string(64, 'a'),
      .staged = {},
  };
}

bool isOpen(int descriptor) {
  return ::fcntl(descriptor, F_GETFD) != -1;  // NOLINT(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
}

// aur-build-workflow T-007, REQ-F-051, REQ-F-055, REQ-NF-005: PrepareLocalPlan in the plan service.
class LocalPlanServiceTest : public ::testing::Test {
 public:
  LocalPlanServiceTest()
      : service(PlanService::Dependencies{
            .engine = engine,
            .authorizer = authorizer,
            .identities = identities,
            .ids = ids,
            .clock = clock,
            .runner = runner,
            .terminator = terminator,
            .scratch = nullptr,
            .stager = &stager,
            .journal = [this](const std::string& line) { journal.push_back(line); },
        }) {
    identities.set(":1.10", 1000);
    engine.resolveScript = [this](const PlanRequest& request) -> std::expected<ResolvedPlan, TransactionFailure> {
      resolved.push_back(request);
      ResolvedPlan plan;
      plan.action = PlanAction::InstallLocal;
      for (const auto& name : request.names) {
        plan.changes.push_back(PlannedChange{
            .name = name,
            .kind = ChangeKind::Target,
            .old_version = {},
            .new_version = "1.0-1",
            .repository = "local",
            .download_bytes = 0,
        });
      }
      return plan;
    };
  }

  // Opens a fresh descriptor per call so the test can see that the service closed it.
  static OwnedDescriptor descriptor() {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): open(2) is variadic.
    return OwnedDescriptor(::open("/dev/null", O_RDONLY | O_CLOEXEC));
  }

  struct Outcome {
    std::optional<PlanService::Prepared> prepared;
    std::optional<TransactionFailure> failure;
  };

  Outcome prepareLocal(std::vector<LocalPackage> packages, const std::vector<std::string>& selected,
                       std::string_view build = kBuild, std::optional<std::size_t> descriptorCount = std::nullopt) {
    std::vector<OwnedDescriptor> descriptors;
    for (std::size_t index = 0; index < descriptorCount.value_or(packages.size()); ++index) {
      descriptors.push_back(descriptor());
      opened.push_back(descriptors.back().get());
    }
    Outcome outcome;
    service.prepareLocal(":1.10", build, std::move(packages), std::move(descriptors), selected, {},
                         [&outcome](auto result) {
                           if (result) {
                             outcome.prepared = std::move(*result);
                           } else {
                             outcome.failure = std::move(result.error());
                           }
                         });
    return outcome;
  }

  std::optional<ExecutionResult> execute(const PlanId& plan_id) {
    std::optional<ExecutionResult> result;
    service.execute(":1.10", plan_id, [&result](ExecutionResult outcome) { result = std::move(outcome); });
    return result;
  }

  FakeClock clock;
  FakeTransactionEngine engine;
  FakeAuthorizer authorizer;
  FakeCallerIdentity identities;
  FakePlanIdGenerator ids;
  ManualWorkRunner runner;
  RecordingTerminator terminator;
  FakeStager stager;
  std::vector<std::string> journal;
  std::vector<PlanRequest> resolved;
  std::vector<int> opened;
  PlanService service;
};

TEST_F(LocalPlanServiceTest, DisconnectDuringStagingDiscardsTheRootAndReleasesTheSlot) {
  runner.deferred = true;
  std::vector<OwnedDescriptor> descriptors;
  descriptors.push_back(descriptor());
  bool refused = false;
  service.prepareLocal(":1.10", kBuild, {package("tool")}, std::move(descriptors), {"tool"}, {},
                       [&refused](const auto& result) { refused = !result; });
  ASSERT_TRUE(service.slotBusy());
  identities.forget(":1.10");
  service.callerGone(":1.10");
  runner.runPending();
  EXPECT_TRUE(refused);
  EXPECT_FALSE(service.slotBusy());
  EXPECT_EQ(stager.discarded.size(), 1U);
}

TEST_F(LocalPlanServiceTest, ShutdownDiscardsPreparedLocalRoots) {
  ASSERT_TRUE(prepareLocal({package("tool")}, {"tool"}).prepared);
  ASSERT_TRUE(service.shutdownRequested());
  service.discardPending();
  EXPECT_EQ(stager.discarded.size(), 1U);
}

TEST_F(LocalPlanServiceTest, APreparedLocalPlanResolvesTheStagedCopiesAndClosesTheDescriptors) {
  const auto outcome = prepareLocal({package("tool"), package("tool-libs")}, {"tool", "tool-libs"});
  ASSERT_TRUE(outcome.prepared.has_value());
  EXPECT_EQ(stager.calls, 1);
  ASSERT_EQ(resolved.size(), 1U);
  EXPECT_EQ(resolved.front().action, PlanAction::InstallLocal);
  ASSERT_TRUE(resolved.front().local.has_value());
  EXPECT_EQ(resolved.front().local->packages[0].staged, "/state/local-x/0.pkg");
  EXPECT_EQ(resolved.front().local->packages[1].staged, "/state/local-x/1.pkg");
  for (const int descriptor : opened) {
    EXPECT_FALSE(isOpen(descriptor)) << descriptor;
  }
  EXPECT_THAT(journal, Contains(HasSubstr("prepared build=" + std::string(kBuild))));
  EXPECT_THAT(journal, Not(Contains(HasSubstr("/state"))));  // no path in the journal
}

TEST_F(LocalPlanServiceTest, AnInvalidRequestReadsNoFileAndClosesTheDescriptors) {
  const auto badBuild = prepareLocal({package("tool")}, {"tool"}, "not-a-build-id");
  ASSERT_TRUE(badBuild.failure.has_value());
  EXPECT_EQ(badBuild.failure->code, TransactionErrorCode::InvalidArgument);
  const auto countMismatch = prepareLocal({package("tool")}, {"tool"}, kBuild, 2);
  ASSERT_TRUE(countMismatch.failure.has_value());
  EXPECT_EQ(countMismatch.failure->code, TransactionErrorCode::InvalidArgument);
  EXPECT_EQ(stager.calls, 0);
  EXPECT_TRUE(resolved.empty());
  for (const int descriptor : opened) {
    EXPECT_FALSE(isOpen(descriptor)) << descriptor;
  }
}

TEST_F(LocalPlanServiceTest, AStagingFailureIsRepliedAndJournaled) {
  stager.refuse =
      TransactionFailure{.code = TransactionErrorCode::PackageFileInvalid, .names = {"tool"}, .choices = {}};
  const auto outcome = prepareLocal({package("tool")}, {"tool"});
  ASSERT_TRUE(outcome.failure.has_value());
  EXPECT_EQ(outcome.failure->code, TransactionErrorCode::PackageFileInvalid);
  EXPECT_TRUE(resolved.empty());
  EXPECT_THAT(journal, Contains(HasSubstr("outcome=PackageFileInvalid")));
}

TEST_F(LocalPlanServiceTest, ARefusedResolutionDiscardsTheStagingRoot) {
  engine.resolveScript = [](const PlanRequest&) -> std::expected<ResolvedPlan, TransactionFailure> {
    return std::unexpected(
        TransactionFailure{.code = TransactionErrorCode::IdentityMismatch, .names = {"tool"}, .choices = {}});
  };
  const auto outcome = prepareLocal({package("tool")}, {"tool"});
  ASSERT_TRUE(outcome.failure.has_value());
  EXPECT_EQ(outcome.failure->code, TransactionErrorCode::IdentityMismatch);
  EXPECT_THAT(stager.discarded, ElementsAre("/state/local-x"));
  EXPECT_EQ(service.planCount(), 0U);
}

TEST_F(LocalPlanServiceTest, ExecuteAsksForTheLocalActionAndASuccessRemovesTheStagingRoot) {
  const auto outcome = prepareLocal({package("tool")}, {"tool"});
  ASSERT_TRUE(outcome.prepared.has_value());
  const auto result = execute(outcome.prepared->id);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->outcome, holonight_packages_domain::ExecutionOutcome::Succeeded);
  ASSERT_EQ(authorizer.requests().size(), 1U);
  EXPECT_EQ(authorizer.requests().front().action_id, "org.holonight.packages.install-local");
  EXPECT_THAT(stager.discarded, ElementsAre("/state/local-x"));
  EXPECT_THAT(journal, Contains(HasSubstr("build=" + std::string(kBuild) + " packages=tool@1.0-1 outcome=Succeeded")));
}

TEST_F(LocalPlanServiceTest, ASecondExecuteIsPlanNotFoundAndTheJournalHoldsTheBuildId) {
  const auto outcome = prepareLocal({package("tool")}, {"tool"});
  ASSERT_TRUE(outcome.prepared.has_value());
  ASSERT_TRUE(execute(outcome.prepared->id).has_value());
  const auto again = execute(outcome.prepared->id);
  ASSERT_TRUE(again.has_value());
  EXPECT_EQ(again->failure.code, TransactionErrorCode::PlanNotFound);
  EXPECT_EQ(engine.executeCalls(), 1);
  EXPECT_THAT(journal, Contains(HasSubstr(std::string(kBuild))));
}

TEST_F(LocalPlanServiceTest, ADeniedAuthorizationInstallsNothingAndKeepsTheStagedCopy) {
  authorizer.answer = holonight_packages_application::AuthorizationDecision::NotAuthorized;
  const auto outcome = prepareLocal({package("tool")}, {"tool"});
  ASSERT_TRUE(outcome.prepared.has_value());
  const auto result = execute(outcome.prepared->id);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->failure.code, TransactionErrorCode::NotAuthorized);
  EXPECT_EQ(engine.executeCalls(), 0);
  EXPECT_TRUE(stager.discarded.empty());  // the user may try again
  EXPECT_EQ(service.planCount(), 1U);
}

TEST_F(LocalPlanServiceTest, AThirdPendingLocalPlanIsBusy) {
  ASSERT_TRUE(prepareLocal({package("a")}, {"a"}).prepared.has_value());
  ASSERT_TRUE(prepareLocal({package("b")}, {"b"}).prepared.has_value());
  const auto third = prepareLocal({package("c")}, {"c"});
  ASSERT_TRUE(third.failure.has_value());
  EXPECT_EQ(third.failure->code, TransactionErrorCode::Busy);
  EXPECT_EQ(stager.calls, 2);
}

TEST_F(LocalPlanServiceTest, OneJournalLinePerRequestAndOutcome) {
  const auto outcome = prepareLocal({package("tool")}, {"tool"});
  ASSERT_TRUE(outcome.prepared.has_value());
  ASSERT_TRUE(execute(outcome.prepared->id).has_value());
  ASSERT_EQ(journal.size(), 3U);
  EXPECT_THAT(journal[0], HasSubstr("local plan request build="));
  EXPECT_THAT(journal[1], HasSubstr(" prepared build="));
  EXPECT_THAT(journal[2], HasSubstr("outcome=Succeeded"));
}

}  // namespace
}  // namespace holonight_packages_application
