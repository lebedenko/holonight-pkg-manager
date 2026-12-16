#pragma once

#include "holonight_packages_domain/batch_types.h"
#include "holonight_packages_domain/build_pipeline.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// aur-bulk-update DESIGN 5.4: the GUI's view of org.holonight.Packages1.Batches. Qt-free; DBusBatchesClient implements
// it, BatchFlow and the tests use it. The reply types are also the decoded wire types of BatchesProtocol. A member's
// review and log stay on the Builds interface (BuildPipelinePort, F-8).
namespace holonight_packages_domain {

struct BatchBeginReply {
  BuildResult result;
  BatchRef batch;                              // empty on a refusal
  std::vector<std::string> toolchain_missing;  // the toolchain plan's names, when not empty

  bool operator==(const BatchBeginReply&) const = default;
};

struct BatchContinueReply {
  BuildResult result;
  std::vector<MissingDependency> missing;  // what plan (a) installs, each with the members that need it

  bool operator==(const BatchContinueReply&) const = default;
};

struct BatchGetReply {
  BuildResult result;
  BatchSummary batch;

  bool operator==(const BatchGetReply&) const = default;
};

enum class MemberDecision : std::uint8_t { Approve, Drop };
[[nodiscard]] std::string_view memberDecisionName(MemberDecision decision) noexcept;

// The reasons the GUI may end a batch with (End): a toolchain or a plan (a) that did not succeed.
enum class BatchEndReason : std::uint8_t {
  ToolchainDeclined,
  ToolchainFailed,
  DependenciesDeclined,
  DependenciesFailed,
};
[[nodiscard]] std::string_view batchEndReasonName(BatchEndReason reason) noexcept;

// The helper outcome of the batch install (EndInstall, DESIGN 5.4 step 8).
enum class BatchInstallEnd : std::uint8_t { Installed, Refused, Busy, Dismissed, NotAuthorized, Failed, Unknown };
[[nodiscard]] std::string_view batchInstallEndName(BatchInstallEnd end) noexcept;

class BatchPipelinePort {
 public:
  template <typename T>
  using Done = BuildPipelinePort::Done<T>;

  struct Events {
    std::function<void(const BatchSummary& batch)> batch_changed;
    std::function<void(bool available)> availability_changed;
  };

  BatchPipelinePort() = default;
  BatchPipelinePort(const BatchPipelinePort&) = delete;
  BatchPipelinePort& operator=(const BatchPipelinePort&) = delete;
  BatchPipelinePort(BatchPipelinePort&&) = delete;
  BatchPipelinePort& operator=(BatchPipelinePort&&) = delete;
  virtual ~BatchPipelinePort();

  // One follower: the batch flow.
  virtual void setEvents(Events events) = 0;
  [[nodiscard]] virtual bool available() const = 0;

  // Every `done` runs once, on the caller's thread, never inside the call.
  virtual void listCandidates(Done<std::vector<CandidateSummary>> done) = 0;
  virtual void begin(const std::vector<std::string>& pkgbases, Done<BatchBeginReply> done) = 0;
  virtual void plan(const BatchRef& batch, Done<BuildResult> done) = 0;
  // `commit` is the reviewed commit for Approve and empty for Drop.
  virtual void decide(const BatchRef& batch, const std::string& pkgbase, MemberDecision decision,
                      const std::string& commit, Done<BuildResult> done) = 0;
  virtual void continueReview(const BatchRef& batch, Done<BatchContinueReply> done) = 0;
  virtual void startBuilds(const BatchRef& batch, Done<BuildResult> done) = 0;
  virtual void end(const BatchRef& batch, BatchEndReason reason, Done<BuildResult> done) = 0;
  virtual void skip(const BatchRef& batch, Done<BuildResult> done) = 0;
  virtual void cancel(const BatchRef& batch, Done<BuildResult> done) = 0;
  virtual void get(const BatchRef& batch, Done<BatchGetReply> done) = 0;
  virtual void list(Done<std::vector<BatchSummary>> done) = 0;
  virtual void beginInstall(const BatchRef& batch, const std::vector<std::string>& pkgbases,
                            Done<BuildBeginInstallReply> done) = 0;
  virtual void endInstall(const BatchRef& batch, BatchInstallEnd end, Done<BuildResult> done) = 0;
  virtual void discard(const BatchRef& batch, Done<BuildResult> done) = 0;
  virtual void cleanup(const BatchRef& batch, Done<std::vector<std::string>> done) = 0;
  virtual void dismissCleanup(const BatchRef& batch, Done<void> done) = 0;
};

}  // namespace holonight_packages_domain
