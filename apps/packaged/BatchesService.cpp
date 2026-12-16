#include "BatchesService.h"

#include "BuildHost.h"
#include "holonight_packages_build/build_reasons.h"

#include <QDBusUnixFileDescriptor>

#include <utility>

using holonight_packages_build_runner::BatchDecision;
using holonight_packages_build_runner::BatchInstallOutcome;
using holonight_packages_build_runner::BatchInstallReply;
using holonight_packages_build_runner::ContinueReply;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::CandidateSummary;

using namespace Qt::StringLiterals;

namespace {

using Result = BatchesService::Result;
using Batches = BuildHost::Batches;

Result reasonResult(BuildReason reason) {
  return {.reason = reason, .text = holonight_packages_build::buildReasonText(reason, {})};
}

Result unavailable() { return reasonResult(BuildReason::BuildUnavailable); }

InvalidBuildsArgument invalid(const char* what) {
  return {.message = QStringLiteral("invalid %1").arg(QLatin1StringView(what))};
}

// A batch id: 32 lowercase hex characters, as a build id (DESIGN 4.1).
std::optional<std::string> batchRef(const QString& text) {
  std::string batch = text.toStdString();
  return holonight_packages_domain::isValidBuildRef(batch) ? std::optional(std::move(batch)) : std::nullopt;
}

std::optional<std::vector<std::string>> packageNames(const QStringList& list) {
  std::vector<std::string> names;
  names.reserve(static_cast<std::size_t>(list.size()));
  for (const QString& name : list) {
    names.push_back(name.toStdString());
    if (!holonight_packages_domain::isValidBuildPackageName(names.back())) {
      return std::nullopt;
    }
  }
  return names;
}

// The reasons that only the client can see (DESIGN 5.1, End).
std::optional<BuildReason> endReason(const QString& reason) {
  if (reason == u"toolchain_declined") {
    return BuildReason::ToolchainDeclined;
  }
  if (reason == u"toolchain_failed") {
    return BuildReason::ToolchainFailed;
  }
  if (reason == u"dependencies_declined") {
    return BuildReason::DependenciesDeclined;
  }
  if (reason == u"dependencies_failed") {
    return BuildReason::DependenciesFailed;
  }
  return std::nullopt;
}

std::optional<BatchInstallOutcome> installOutcome(const QString& outcome) {
  static const std::vector<std::pair<QString, BatchInstallOutcome>> kOutcomes{
      {u"installed"_s, BatchInstallOutcome::Installed},
      {u"refused"_s, BatchInstallOutcome::Refused},
      {u"busy"_s, BatchInstallOutcome::Busy},
      {u"dismissed"_s, BatchInstallOutcome::Dismissed},
      {u"not_authorized"_s, BatchInstallOutcome::NotAuthorized},
      {u"failed"_s, BatchInstallOutcome::Failed},
      {u"unknown"_s, BatchInstallOutcome::Unknown},
  };
  for (const auto& [name, value] : kOutcomes) {
    if (name == outcome) {
      return value;
    }
  }
  return std::nullopt;
}

}  // namespace

BatchesService::BatchesService(BuildHost* host, Signals sinks, QObject* parent)
    : QObject(parent), host_(host != nullptr && host->hasBatches() ? host : nullptr), sinks_(std::move(sinks)) {
  if (host_ != nullptr) {
    connect(host_, &BuildHost::batchChanged, this, [this](const BatchSummary& batch) {
      if (sinks_.batch_changed) {
        sinks_.batch_changed(batch);
      }
    });
  }
}

void BatchesService::listCandidates(Sink<std::vector<CandidateSummary>> done) {
  if (host_ == nullptr) {
    done({});
    return;
  }
  (void)host_->callBatch<std::vector<CandidateSummary>>(
      [](Batches& batches) {
        std::vector<CandidateSummary> rows;
        for (const auto& candidate : batches.candidates()) {
          rows.push_back(Batches::summaryOf(candidate));
        }
        return rows;
      },
      std::move(done));
}

BatchesService::Refusal BatchesService::begin(const QStringList& pkgbases, Sink<batches_wire::BeginData> done) {
  auto names = packageNames(pkgbases);
  if (!names) {
    return invalid("pkgbase");
  }
  if (host_ == nullptr) {
    done({.result = unavailable(), .batch = {}, .toolchain_missing = {}});
    return std::nullopt;
  }
  (void)host_->callBatch<batches_wire::BeginData>(
      [names = std::move(*names)](Batches& batches) {
        auto reply = batches.begin(names);
        return batches_wire::BeginData{
            .result = std::move(reply.result),
            .batch = std::move(reply.batch),
            .toolchain_missing = std::move(reply.toolchain_missing),
        };
      },
      std::move(done));
  return std::nullopt;
}

BatchesService::Refusal BatchesService::resultCall(const QString& batch,
                                                   std::function<Result(Batches&, const std::string&)> work,
                                                   Sink<Result> done) {
  const auto ref = batchRef(batch);
  if (!ref) {
    return invalid("batch id");
  }
  if (host_ == nullptr) {
    done(unavailable());
    return std::nullopt;
  }
  (void)host_->callBatch<Result>([ref = *ref, work = std::move(work)](Batches& batches) { return work(batches, ref); },
                                 std::move(done));
  return std::nullopt;
}

BatchesService::Refusal BatchesService::plan(const QString& batch, Sink<Result> done) {
  return resultCall(
      batch, [](Batches& batches, const std::string& ref) { return batches.startPlan(ref); }, std::move(done));
}

BatchesService::Refusal BatchesService::decide(const QString& batch, const QString& pkgbase, const QString& decision,
                                               const QString& commit, Sink<Result> done) {
  const std::string member = pkgbase.toStdString();
  const std::string pinned = commit.toStdString();
  if (!holonight_packages_domain::isValidBuildPackageName(member)) {
    return invalid("pkgbase");
  }
  if (decision != u"approve" && decision != u"drop") {
    return invalid("decision");
  }
  const bool approve = decision == u"approve";
  if (approve ? !holonight_packages_domain::isValidCommitId(pinned) : !pinned.empty()) {
    return invalid("commit");
  }
  return resultCall(
      batch,
      [member, pinned, approve](Batches& batches, const std::string& ref) {
        return batches.decide(ref, member, approve ? BatchDecision::Approve : BatchDecision::Drop, pinned);
      },
      std::move(done));
}

BatchesService::Refusal BatchesService::continueReview(const QString& batch, Sink<batches_wire::ContinueData> done) {
  const auto ref = batchRef(batch);
  if (!ref) {
    return invalid("batch id");
  }
  if (host_ == nullptr) {
    done({.result = unavailable(), .missing = {}});
    return std::nullopt;
  }
  (void)host_->callBatch<batches_wire::ContinueData>(
      [ref = *ref](Batches& batches) {
        ContinueReply reply = batches.continueReview(ref);
        return batches_wire::ContinueData{.result = std::move(reply.result), .missing = std::move(reply.missing)};
      },
      std::move(done));
  return std::nullopt;
}

BatchesService::Refusal BatchesService::startBuilds(const QString& batch, Sink<Result> done) {
  return resultCall(
      batch, [](Batches& batches, const std::string& ref) { return batches.startBuilds(ref); }, std::move(done));
}

BatchesService::Refusal BatchesService::end(const QString& batch, const QString& reason, Sink<Result> done) {
  const auto code = endReason(reason);
  if (!code) {
    return invalid("end reason");
  }
  return resultCall(
      batch, [code = *code](Batches& batches, const std::string& ref) { return batches.end(ref, code); },
      std::move(done));
}

BatchesService::Refusal BatchesService::skip(const QString& batch, Sink<Result> done) {
  return resultCall(batch, [](Batches& batches, const std::string& ref) { return batches.skip(ref); }, std::move(done));
}

BatchesService::Refusal BatchesService::cancel(const QString& batch, Sink<Result> done) {
  const auto ref = batchRef(batch);
  // A cancel during the pre-checks ends the git step of the member that is checked now (as Builds.Cancel does).
  if (ref && host_ != nullptr) {
    if (const auto known = host_->batch(*ref); known && known->state == BatchState::Planning) {
      host_->interrupt();
    }
  }
  return resultCall(
      batch, [](Batches& batches, const std::string& reference) { return batches.cancel(reference); }, std::move(done));
}

std::expected<batches_wire::GetData, InvalidBuildsArgument> BatchesService::get(const QString& batch) const {
  const auto ref = batchRef(batch);
  if (!ref) {
    return std::unexpected(invalid("batch id"));
  }
  if (host_ == nullptr) {
    return batches_wire::GetData{.result = unavailable(), .batch = {}};
  }
  auto summary = host_->batch(*ref);
  if (!summary) {
    return batches_wire::GetData{.result = reasonResult(BuildReason::UnknownBuild), .batch = {}};
  }
  return batches_wire::GetData{.result = {}, .batch = std::move(*summary)};
}

std::vector<BatchSummary> BatchesService::list() const {
  if (host_ == nullptr) {
    return {};
  }
  // DESIGN 5.1: the open batches, and the ended ones that still offer a cleanup.
  auto batches = host_->batches();
  std::erase_if(batches,
                [](const BatchSummary& batch) { return batch.state == BatchState::Ended && batch.build_only.empty(); });
  return batches;
}

BatchesService::Refusal BatchesService::beginInstall(const QString& batch, const QStringList& selected,
                                                     const QString& caller,
                                                     Sink<BuildsService::BeginInstallOutcome> done) {
  const auto ref = batchRef(batch);
  if (!ref) {
    return invalid("batch id");
  }
  auto names = packageNames(selected);
  if (!names) {
    return invalid("pkgbase");
  }
  if (host_ == nullptr) {
    done({.result = unavailable(), .files = {}});
    return std::nullopt;
  }
  (void)host_->callBatch<BuildsService::BeginInstallOutcome>(
      [ref = *ref, names = std::move(*names), caller = caller.toStdString()](Batches& batches) {
        BatchInstallReply reply = batches.beginInstall(ref, names, caller);
        BuildsService::BeginInstallOutcome outcome{.result = std::move(reply.result), .files = {}};
        for (const auto& opened : reply.files) {
          // QDBusUnixFileDescriptor duplicates the descriptor; the engine's copy closes with the reply. No path.
          outcome.files.push_back(builds_wire::ArtifactFileWire{
              .pkgname = QString::fromStdString(opened.file.pkgname),
              .pkgbase = QString::fromStdString(opened.file.pkgbase),
              .version = QString::fromStdString(opened.file.version),
              .arch = QString::fromStdString(opened.file.arch),
              .sha256 = QString::fromStdString(opened.file.sha256),
              .descriptor = QDBusUnixFileDescriptor(opened.descriptor.descriptor()),
          });
        }
        return outcome;
      },
      std::move(done));
  return std::nullopt;
}

BatchesService::Refusal BatchesService::endInstall(const QString& batch, const QString& outcome, const QString& caller,
                                                   Sink<Result> done) {
  const auto value = installOutcome(outcome);
  if (!value) {
    return invalid("outcome");
  }
  return resultCall(
      batch,
      [value = *value, caller = caller.toStdString()](Batches& batches, const std::string& ref) {
        return batches.endInstall(ref, value, caller);
      },
      std::move(done));
}

BatchesService::Refusal BatchesService::discard(const QString& batch, Sink<Result> done) {
  return resultCall(
      batch, [](Batches& batches, const std::string& ref) { return batches.discard(ref); }, std::move(done));
}

BatchesService::Refusal BatchesService::cleanup(const QString& batch, Sink<std::vector<std::string>> done) {
  const auto ref = batchRef(batch);
  if (!ref) {
    return invalid("batch id");
  }
  if (host_ == nullptr) {
    done({});
    return std::nullopt;
  }
  (void)host_->callBatch<std::vector<std::string>>([ref = *ref](Batches& batches) { return batches.cleanup(ref); },
                                                   std::move(done));
  return std::nullopt;
}

BatchesService::Refusal BatchesService::dismissCleanup(const QString& batch, Sink<bool> done) {
  const auto ref = batchRef(batch);
  if (!ref) {
    return invalid("batch id");
  }
  if (host_ == nullptr) {
    done(true);
    return std::nullopt;
  }
  (void)host_->callBatch<bool>([ref = *ref](Batches& batches) { return batches.dismissCleanup(ref).ok(); },
                               std::move(done));
  return std::nullopt;
}

void BatchesService::clientLeft(const QString& client) {
  if (host_ != nullptr) {
    host_->installCallerLeft(client.toStdString());
  }
}
