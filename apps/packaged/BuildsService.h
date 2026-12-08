#pragma once

#include "BuildsProtocol.h"
#include "holonight_packages_domain/build_types.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class BuildHost;

// A malformed argument: the only D-Bus error of the Builds interface (DESIGN 5.1).
struct InvalidBuildsArgument {
  QString message;
};

// G-B10: 2 000 targeted LogLine signals per second with a burst of 2 000. A line that is not admitted is still kept and
// numbered; the client sees the gap and calls Attach.
class LogTokenBucket {
 public:
  using Clock = std::function<std::chrono::steady_clock::time_point()>;
  explicit LogTokenBucket(double rate = 2000.0, double burst = 2000.0, Clock clock = {});
  [[nodiscard]] bool admit();

 private:
  double rate_;
  double burst_;
  double tokens_;
  Clock clock_;
  std::chrono::steady_clock::time_point last_;
};

// aur-build-workflow DESIGN 5.5: the request handler of org.holonight.Packages1.Builds (the pattern of
// SourcesService). Main thread. It validates arguments, answers from the BuildHost snapshot where it can, and queues
// the rest to the engine; its replies and signals go to sinks, so tests drive it without D-Bus. Without a host
// (no cache or state directory) every method answers build_unavailable.
class BuildsService : public QObject {
  Q_OBJECT

 public:
  template <typename T>
  using Sink = std::function<void(T)>;
  using Refusal = std::optional<InvalidBuildsArgument>;

  struct BeginInstallOutcome {
    holonight_packages_domain::BuildResult result;
    QList<builds_wire::ArtifactFileWire> files;
  };

  struct Signals {
    std::function<void(const builds_wire::StateChangedData& change)> state_changed;
    // A LogLine for one client (a unique bus name).
    std::function<void(const QString& client, const builds_wire::LogLineData& line)> log_line;
  };

  BuildsService(BuildHost* host, Signals sinks, LogTokenBucket bucket = LogTokenBucket(), QObject* parent = nullptr);

  // The signal sinks; the adaptor is made after the service.
  void setSignals(Signals sinks) { sinks_ = std::move(sinks); }

  void checkToolchain(Sink<std::vector<std::string>> done);
  Refusal plan(const QString& pkgname, const QString& intent, Sink<builds_wire::PlanReplyData> done);
  Refusal reviewPlan(const QString& build, Sink<builds_wire::PlanReplyData> done);
  Refusal reviewFiles(const QString& build, Sink<builds_wire::ReviewFilesData> done);
  Refusal reviewText(const QString& build, uint index, const QString& view, Sink<builds_wire::ReviewTextData> done);
  Refusal approve(const QString& build, const QString& commit, Sink<holonight_packages_domain::BuildResult> done);
  Refusal start(const QString& build, Sink<holonight_packages_domain::BuildResult> done);
  Refusal cancel(const QString& build, Sink<holonight_packages_domain::BuildResult> done);
  // Registers `client` for the build's LogLine signals and returns the kept lines after `after`.
  [[nodiscard]] std::expected<builds_wire::AttachData, InvalidBuildsArgument> attach(const QString& build,
                                                                                     quint64 after,
                                                                                     const QString& client);
  Refusal detach(const QString& build, const QString& client);
  [[nodiscard]] std::vector<holonight_packages_domain::BuildSummary> list() const;
  [[nodiscard]] std::expected<builds_wire::ArtifactsData, InvalidBuildsArgument> artifacts(const QString& build) const;
  Refusal beginInstall(const QString& build, const QStringList& selected, const QString& caller,
                       Sink<BeginInstallOutcome> done);
  Refusal endInstall(const QString& build, const QString& outcome, const QString& caller,
                     Sink<holonight_packages_domain::BuildResult> done);
  Refusal discard(const QString& build, Sink<holonight_packages_domain::BuildResult> done);
  Refusal cleanup(const QString& build, Sink<std::vector<std::string>> done);
  Refusal dismissCleanup(const QString& build, Sink<bool> done);
  // A client left the bus: it gets no more LogLine signals.
  void clientLeft(const QString& client);
  // The clients attached to any build, for the adaptor's service watcher.
  [[nodiscard]] std::set<QString> attachedClients() const;

 private:
  void onLogLine(const QString& build, const holonight_packages_domain::BuildLogLine& line);

  BuildHost* host_;
  Signals sinks_;
  LogTokenBucket bucket_;
  std::map<QString, std::set<QString>> attached_;  // build -> unique names
};
