#pragma once

#include "holonight_packages_domain/transaction_error.h"
#include "holonight_packages_domain/transaction_plan.h"
#include "holonight_packages_domain/transaction_progress.h"
#include "holonight_packages_domain/transaction_request.h"
#include "holonight_packages_domain/transaction_result.h"

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <utility>

namespace holonight_packages_domain {

// A plan the helper prepared and the caller may confirm. `plan` is the helper's preview: targets, dependency installs,
// removals and orphans as PlannedChange (kind Target/Dependency/Orphan), the hooks, and the action.
struct PreparedPlan {
  std::string plan_id;  // opaque; held in memory only
  ResolvedPlan plan;
  std::chrono::system_clock::time_point expires_at;  // whole seconds, as sent on the wire
};

// Why a call produced no domain answer, or a refusal the helper returned as a normal reply.
struct ServiceError {
  enum class Kind : std::uint8_t {
    Refused,  // a normal reply carrying a code: PreparePlan refusals, Cancel's PlanNotFound/PastPointOfNoReturn
    HelperUnavailable,  // the helper's name has no owner and cannot be activated, or no bus connection
    NoReply,            // timeout, peer vanished, or a reply that cannot be decoded: the outcome cannot be established
    Rejected,           // the bus returned an error reply (a protocol fault); the helper did not act on the call
  };
  Kind kind = Kind::Rejected;
  TransactionFailure failure;  // meaningful when kind == Refused

  bool operator==(const ServiceError&) const = default;
};

using PrepareReply = std::expected<PreparedPlan, ServiceError>;
// A domain failure of Execute (NotAuthorized, PlanExpired, ...) is a successful reply whose outcome is Failed.
using ExecuteReply = std::expected<ExecutionResult, ServiceError>;
using CancelReply = std::expected<void, ServiceError>;
// The helper's ProtocolVersion property (system-upgrade REQ-F-073, REQ-F-079).
using VersionReply = std::expected<std::uint32_t, ServiceError>;
// GetPlanTotals (install-provider-choice REQ-F-008..010): the totals of a prepared install, remove or local plan.
using TotalsReply = std::expected<PlanTotals, ServiceError>;

// How a protocol probe may reach the helper: the Updates page asks without starting the helper, a click asks with it
// (system-upgrade DESIGN D-11).
enum class ProbeMode : std::uint8_t { NoAutoStart, AutoStart, AutoStartForBuild };

// The port the GUI drives. Implemented by DBusTransactionService (apps/packages) and by FakeTransactionService (tests).
// Contract: every completion callback is called exactly once, on the caller's thread, and never from inside the call
// that started it. The port has no `options` parameter: the adapter sends only what the request holds, the
// install_reason of a dependency install and the providers of an install (install-provider-choice REQ-F-001).
class TransactionService {
 public:
  using PrepareDone = std::function<void(PrepareReply)>;
  using ExecuteDone = std::function<void(ExecuteReply)>;
  using CancelDone = std::function<void(CancelReply)>;
  using VersionDone = std::function<void(VersionReply)>;
  using TotalsDone = std::function<void(TotalsReply)>;
  // Called for every Progress signal of the plan the service prepared last (REQ-F-044), in arrival order.
  using ProgressHandler = std::function<void(const std::string& plan_id, const ProgressUpdate&)>;

  TransactionService() = default;
  TransactionService(const TransactionService&) = delete;
  TransactionService& operator=(const TransactionService&) = delete;
  TransactionService(TransactionService&&) = delete;
  TransactionService& operator=(TransactionService&&) = delete;
  virtual ~TransactionService();

  // Invalidates a previously observed helper capability when the adapter detects an owner change.
  virtual void setCapabilityInvalidatedHandler(const std::function<void()>& /*handler*/) {}
  virtual void setProgressHandler(ProgressHandler handler) = 0;
  // An install or remove calls PreparePlan; a request with PlanAction::Upgrade calls PrepareUpgrade with an empty
  // options map and reports its Syncing progress with an empty plan ID (system-upgrade REQ-F-080).
  virtual void preparePlan(const PlanRequest& request, PrepareDone done) = 0;
  // Only the plan ID goes over the wire (REQ-F-005).
  virtual void execute(const std::string& plan_id, ExecuteDone done) = 0;
  // An empty plan ID cancels this caller's upgrade preparation (system-upgrade REQ-F-032).
  virtual void cancel(const std::string& plan_id, CancelDone done) = 0;
  // An AutoStart probe can authorize one upgrade preparation for the replying owner.
  virtual void queryIdle(const std::function<void(bool)>& done) { done(false); }
  virtual void queryProtocolVersion(ProbeMode mode, VersionDone done) = 0;
  // GetPlanTotals of a plan this caller prepared, without starting the helper (install-provider-choice REQ-F-023,
  // REQ-F-026). The default, for adapters that do not offer it, answers HelperUnavailable at once; a caller treats any
  // error as "no totals".
  virtual void planTotals(const std::string& /*plan_id*/, const TotalsDone& done) {
    done(std::unexpected(ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}}));
  }
};

}  // namespace holonight_packages_domain
