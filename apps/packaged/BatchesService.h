#pragma once

#include "BatchesProtocol.h"
#include "BuildHost.h"
#include "BuildsService.h"
#include "holonight_packages_domain/batch_types.h"
#include "holonight_packages_domain/build_types.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <string>
#include <vector>

// aur-bulk-update DESIGN 5.1, 5.3: the request handler of org.holonight.Packages1.Batches (the pattern of
// BuildsService). Main thread. It validates arguments (a malformed id, pkgbase, decision, reason or outcome is the only
// D-Bus error), answers Get and List from the host snapshot, and queues the rest to the batch engine on the build
// thread. Without a host, or a host without a batch store, every method answers build_unavailable.
class BatchesService : public QObject {
  Q_OBJECT

 public:
  template <typename T>
  using Sink = std::function<void(T)>;
  using Refusal = std::optional<InvalidBuildsArgument>;
  using Result = holonight_packages_domain::BuildResult;

  struct Signals {
    std::function<void(const holonight_packages_domain::BatchSummary& batch)> batch_changed;
  };

  explicit BatchesService(BuildHost* host, Signals sinks = {}, QObject* parent = nullptr);

  void setSignals(Signals sinks) { sinks_ = std::move(sinks); }

  void listCandidates(Sink<std::vector<holonight_packages_domain::CandidateSummary>> done);
  Refusal begin(const QStringList& pkgbases, Sink<batches_wire::BeginData> done);
  Refusal plan(const QString& batch, Sink<Result> done);
  Refusal decide(const QString& batch, const QString& pkgbase, const QString& decision, const QString& commit,
                 Sink<Result> done);
  Refusal continueReview(const QString& batch, Sink<batches_wire::ContinueData> done);
  Refusal startBuilds(const QString& batch, Sink<Result> done);
  Refusal end(const QString& batch, const QString& reason, Sink<Result> done);
  Refusal skip(const QString& batch, Sink<Result> done);
  Refusal cancel(const QString& batch, Sink<Result> done);
  [[nodiscard]] std::expected<batches_wire::GetData, InvalidBuildsArgument> get(const QString& batch) const;
  [[nodiscard]] std::vector<holonight_packages_domain::BatchSummary> list() const;
  Refusal beginInstall(const QString& batch, const QStringList& selected, const QString& caller,
                       Sink<BuildsService::BeginInstallOutcome> done);
  Refusal endInstall(const QString& batch, const QString& outcome, const QString& caller, Sink<Result> done);
  Refusal discard(const QString& batch, Sink<Result> done);
  Refusal cleanup(const QString& batch, Sink<std::vector<std::string>> done);
  Refusal dismissCleanup(const QString& batch, Sink<bool> done);
  // The client that began an install left the bus (DESIGN 5.3 step 11).
  void clientLeft(const QString& client);

 private:
  // Runs a result-only call of the batch engine, or answers build_unavailable.
  Refusal resultCall(const QString& batch, std::function<Result(BuildHost::Batches&, const std::string&)> work,
                     Sink<Result> done);

  BuildHost* host_;
  Signals sinks_;
};
