#pragma once

#include "holonight_packages_domain/build_types.h"
#include "holonight_packages_domain/file_descriptor.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// aur-build-workflow DESIGN 5.1, 5.7: the GUI's view of org.holonight.Packages1.Builds. Qt-free; the D-Bus client
// (DBusBuildsClient) implements the port, the build flow and the tests use it. The reply types are also the decoded
// wire types of holonight_packages_builds_protocol.
namespace holonight_packages_domain {

struct BuildPlanReply {
  BuildResult result;
  BuildSummary summary;  // id empty when no record was created
  ReviewKind review_kind = ReviewKind::Full;
  std::string baseline;
  std::vector<DependencyEntry> dependencies;
  std::vector<BuildOutput> outputs;
  std::vector<std::string> missing_official;  // what plan (a) installs, sorted

  bool operator==(const BuildPlanReply&) const = default;
};

struct BuildReviewFilesReply {
  BuildResult result;
  std::vector<ReviewFileInfo> files;

  bool operator==(const BuildReviewFilesReply&) const = default;
};

struct BuildReviewTextReply {
  BuildResult result;
  std::string text;
  bool truncated = false;
  std::uint64_t total = 0;

  bool operator==(const BuildReviewTextReply&) const = default;
};

struct BuildAttachReply {
  BuildResult result;
  std::uint64_t next_seq = 0;
  std::uint32_t dropped = 0;
  std::vector<BuildLogLine> lines;
  bool live = false;

  bool operator==(const BuildAttachReply&) const = default;
};

struct BuildArtifactsReply {
  BuildResult result;
  std::vector<BuildOutput> outputs;

  bool operator==(const BuildArtifactsReply&) const = default;
};

// One built file handed out by BeginInstall: its identity and a read-only descriptor (never a path).
struct BuiltFileHandle {
  std::string pkgname;
  std::string pkgbase;
  std::string version;
  std::string arch;
  std::string sha256;
  std::shared_ptr<const FileDescriptor> descriptor;
};

struct BuildBeginInstallReply {
  BuildResult result;
  std::vector<BuiltFileHandle> files;
};

struct BuildStateChange {
  BuildRef build;
  BuildState state = BuildState::Planning;
  BuildReason reason = BuildReason::None;
  std::string reason_text;

  bool operator==(const BuildStateChange&) const = default;
};

struct BuildLogEvent {
  BuildRef build;
  BuildLogLine line;

  bool operator==(const BuildLogEvent&) const = default;
};

// The helper outcomes that EndInstall reports (DESIGN 5.1).
enum class InstallOutcome : std::uint8_t { Installed, NotAuthorized, Busy, Refused, Failed, Unknown };
[[nodiscard]] std::string_view installOutcomeName(InstallOutcome outcome) noexcept;

// Why a call has no reply. Timeout is an unknown outcome, not a failure (REQ-NF-002).
enum class PipelineFailure : std::uint8_t {
  Unavailable,  // no service, no Builds interface, or another protocol version
  Timeout,
  BadResponse,  // a D-Bus error or a reply that does not decode
};

class BuildPipelinePort {
 public:
  template <typename T>
  using Done = std::function<void(std::expected<T, PipelineFailure>)>;

  struct Events {
    std::function<void(const BuildStateChange& change)> state_changed;
    std::function<void(const BuildLogEvent& line)> log_line;  // only for builds this client attached to
    std::function<void(bool available)> availability_changed;
  };

  BuildPipelinePort() = default;
  BuildPipelinePort(const BuildPipelinePort&) = delete;
  BuildPipelinePort& operator=(const BuildPipelinePort&) = delete;
  BuildPipelinePort(BuildPipelinePort&&) = delete;
  BuildPipelinePort& operator=(BuildPipelinePort&&) = delete;
  virtual ~BuildPipelinePort();

  // Several flows follow one client (the single build and the batch, aur-bulk-update DESIGN 5.4). Each listener gets
  // every event until it unlistens; an event runs the listeners that were registered when it was emitted.
  using ListenerId = std::uint64_t;
  ListenerId listen(Events events);
  void unlisten(ListenerId listener);
  [[nodiscard]] virtual bool available() const = 0;

  // Every `done` runs once, on the caller's thread, never inside the call.
  virtual void checkToolchain(Done<std::vector<std::string>> done) = 0;
  virtual void plan(const std::string& pkgname, BuildKind intent, Done<BuildPlanReply> done) = 0;
  virtual void reviewPlan(const BuildRef& build, Done<BuildPlanReply> done) = 0;
  virtual void reviewFiles(const BuildRef& build, Done<BuildReviewFilesReply> done) = 0;
  virtual void reviewText(const BuildRef& build, std::uint32_t index, bool diff, Done<BuildReviewTextReply> done) = 0;
  virtual void approve(const BuildRef& build, const std::string& commit, Done<BuildResult> done) = 0;
  virtual void start(const BuildRef& build, Done<BuildResult> done) = 0;
  virtual void cancel(const BuildRef& build, Done<BuildResult> done) = 0;
  virtual void attach(const BuildRef& build, std::uint64_t after, Done<BuildAttachReply> done) = 0;
  virtual void detach(const BuildRef& build, Done<void> done) = 0;
  virtual void list(Done<std::vector<BuildSummary>> done) = 0;
  virtual void artifacts(const BuildRef& build, Done<BuildArtifactsReply> done) = 0;
  virtual void beginInstall(const BuildRef& build, const std::vector<std::string>& selected,
                            Done<BuildBeginInstallReply> done) = 0;
  virtual void endInstall(const BuildRef& build, InstallOutcome outcome, Done<BuildResult> done) = 0;
  virtual void discard(const BuildRef& build, Done<BuildResult> done) = 0;
  virtual void cleanup(const BuildRef& build, Done<std::vector<std::string>> done) = 0;
  virtual void dismissCleanup(const BuildRef& build, Done<void> done) = 0;

 protected:
  void emitStateChanged(const BuildStateChange& change) const;
  void emitLogLine(const BuildLogEvent& line) const;
  void emitAvailability(bool available) const;
  [[nodiscard]] bool hasListeners() const noexcept { return !listeners_.empty(); }

 private:
  std::vector<std::pair<ListenerId, Events>> listeners_;
  ListenerId next_listener_ = 0;
};

}  // namespace holonight_packages_domain
