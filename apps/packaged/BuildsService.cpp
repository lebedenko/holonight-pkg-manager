#include "BuildsService.h"

#include "BuildHost.h"
#include "holonight_packages_build/build_reasons.h"

#include <QDBusUnixFileDescriptor>

#include <algorithm>
#include <utility>

using holonight_packages_build_runner::BeginInstallReply;
using holonight_packages_build_runner::BuildEngine;
using holonight_packages_build_runner::PlanReply;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::BuildSummary;

using namespace Qt::StringLiterals;

namespace {

BuildResult reasonResult(BuildReason reason) {
  return {.reason = reason, .text = holonight_packages_build::buildReasonText(reason, {})};
}

BuildResult unavailable() { return reasonResult(BuildReason::BuildUnavailable); }

// aur-bulk-update DESIGN 5.1: the member of an open batch answers batch_member to the per-build changes.
bool batchMember(const BuildHost& host, const std::string& build) { return !host.batchOf(build).empty(); }

InvalidBuildsArgument invalid(const char* what) {
  return {.message = QStringLiteral("invalid %1").arg(QLatin1StringView(what))};
}

// A build id: 32 lowercase hex characters (DESIGN 4.5).
std::optional<std::string> buildRef(const QString& text) {
  std::string build = text.toStdString();
  return holonight_packages_domain::isValidBuildRef(build) ? std::optional(std::move(build)) : std::nullopt;
}

builds_wire::PlanReplyData planData(PlanReply reply) {
  return {
      .result = std::move(reply.result),
      .summary = reply.build ? BuildEngine::summaryOf(*reply.build) : BuildSummary{},
      .review_kind = reply.review_kind,
      .baseline = std::move(reply.baseline),
      .dependencies = std::move(reply.dependencies),
      .outputs = std::move(reply.outputs),
      .missing_official = std::move(reply.missing_official),
  };
}

// The helper outcomes that EndInstall accepts (DESIGN 5.1).
const QStringList& outcomes() {
  static const QStringList kOutcomes{
      u"installed"_s, u"not_authorized"_s, u"busy"_s, u"refused"_s, u"failed"_s, u"unknown"_s,
  };
  return kOutcomes;
}

}  // namespace

LogTokenBucket::LogTokenBucket(double rate, double burst, Clock clock)
    : rate_(rate),
      burst_(burst),
      tokens_(burst),
      clock_(clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); })),
      last_(clock_()) {}

bool LogTokenBucket::admit() {
  const auto now = clock_();
  const std::chrono::duration<double> elapsed = now - last_;
  last_ = now;
  tokens_ = std::min(burst_, tokens_ + (elapsed.count() * rate_));
  if (tokens_ < 1.0) {
    return false;
  }
  tokens_ -= 1.0;
  return true;
}

BuildsService::BuildsService(BuildHost* host, Signals sinks, LogTokenBucket bucket, QObject* parent)
    : QObject(parent), host_(host), sinks_(std::move(sinks)), bucket_(std::move(bucket)) {
  if (host_ != nullptr) {
    connect(host_, &BuildHost::stateChanged, this, [this](const BuildSummary& summary) {
      if (sinks_.state_changed) {
        sinks_.state_changed(builds_wire::StateChangedData{
            .build = summary.id,
            .state = summary.state,
            .reason = summary.reason,
            .reason_text = summary.reason_text,
        });
      }
    });
    connect(host_, &BuildHost::logLine, this, &BuildsService::onLogLine);
  }
}

void BuildsService::onLogLine(const QString& build, const holonight_packages_domain::BuildLogLine& line) {
  const auto found = attached_.find(build);
  if (found == attached_.end() || found->second.empty() || !sinks_.log_line) {
    return;  // no client attached: no signal and no token spent
  }
  if (!bucket_.admit()) {
    return;  // kept and numbered; the client refills the gap with Attach
  }
  const builds_wire::LogLineData data{.build = build.toStdString(), .line = line};
  for (const QString& client : found->second) {
    sinks_.log_line(client, data);
  }
}

void BuildsService::checkToolchain(Sink<std::vector<std::string>> done) {
  if (host_ == nullptr) {
    done({});
    return;
  }
  host_->call<std::vector<std::string>>([](BuildEngine& engine) { return engine.checkToolchain(); }, std::move(done));
}

BuildsService::Refusal BuildsService::plan(const QString& pkgname, const QString& intent,
                                           Sink<builds_wire::PlanReplyData> done) {
  const auto kind = holonight_packages_domain::parseBuildKind(intent.toStdString());
  if (!kind) {
    return invalid("intent");
  }
  if (host_ == nullptr) {
    done(builds_wire::PlanReplyData{.result = unavailable()});
    return std::nullopt;
  }
  if (host_->batchRunning()) {
    done(builds_wire::PlanReplyData{.result = reasonResult(BuildReason::BatchRunning)});
    return std::nullopt;
  }
  // The name is checked by the engine: an invalid one is the refusal invalid_name, not a malformed argument.
  host_->callLater<PlanReply>(
      [name = pkgname.toStdString(), kind = *kind](BuildEngine& engine, std::function<void(PlanReply)> reply) {
        engine.plan(name, kind, std::move(reply));
      },
      [done = std::move(done)](PlanReply reply) { done(planData(std::move(reply))); });
  return std::nullopt;
}

BuildsService::Refusal BuildsService::reviewPlan(const QString& build, Sink<builds_wire::PlanReplyData> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done(builds_wire::PlanReplyData{.result = unavailable()});
    return std::nullopt;
  }
  host_->touchBatchOf(*ref);
  host_->call<PlanReply>([ref = *ref](BuildEngine& engine) { return engine.reviewPlan(ref); },
                         [done = std::move(done)](PlanReply reply) { done(planData(std::move(reply))); });
  return std::nullopt;
}

BuildsService::Refusal BuildsService::reviewFiles(const QString& build, Sink<builds_wire::ReviewFilesData> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done({.result = unavailable(), .files = {}});
    return std::nullopt;
  }
  host_->touchBatchOf(*ref);
  host_->call<builds_wire::ReviewFilesData>(
      [ref = *ref](BuildEngine& engine) {
        auto reply = engine.reviewFiles(ref);
        return builds_wire::ReviewFilesData{.result = std::move(reply.result), .files = std::move(reply.files)};
      },
      std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::reviewText(const QString& build, uint index, const QString& view,
                                                 Sink<builds_wire::ReviewTextData> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (view != u"file" && view != u"diff") {
    return invalid("view");
  }
  if (host_ == nullptr) {
    done({.result = unavailable(), .text = {}, .truncated = false, .total = 0});
    return std::nullopt;
  }
  host_->touchBatchOf(*ref);
  host_->call<builds_wire::ReviewTextData>(
      [ref = *ref, index, diff = view == u"diff"](BuildEngine& engine) {
        auto reply = engine.reviewText(ref, index, diff);
        return builds_wire::ReviewTextData{
            .result = std::move(reply.result),
            .text = std::move(reply.text),
            .truncated = reply.truncated,
            .total = reply.total,
        };
      },
      std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::approve(const QString& build, const QString& commit, Sink<BuildResult> done) {
  const auto ref = buildRef(build);
  const std::string pinned = commit.toStdString();
  if (!ref) {
    return invalid("build id");
  }
  if (!holonight_packages_domain::isValidCommitId(pinned)) {
    return invalid("commit");
  }
  if (host_ == nullptr) {
    done(unavailable());
    return std::nullopt;
  }
  if (batchMember(*host_, *ref)) {
    done(reasonResult(BuildReason::BatchMember));
    return std::nullopt;
  }
  host_->call<BuildResult>([ref = *ref, pinned](BuildEngine& engine) { return engine.approve(ref, pinned); },
                           std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::start(const QString& build, Sink<BuildResult> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done(unavailable());
    return std::nullopt;
  }
  if (batchMember(*host_, *ref)) {
    done(reasonResult(BuildReason::BatchMember));
    return std::nullopt;
  }
  host_->call<BuildResult>([ref = *ref](BuildEngine& engine) { return engine.start(ref); }, std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::cancel(const QString& build, Sink<BuildResult> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done(unavailable());
    return std::nullopt;
  }
  if (batchMember(*host_, *ref)) {
    done(reasonResult(BuildReason::BatchMember));
    return std::nullopt;
  }
  // A cancel during planning ends the git step at once; the queued cancel then finds the record (DESIGN 6.3).
  const auto before = host_->summary(*ref);
  const bool planning = before && before->state == BuildState::Planning;
  if (planning) {
    host_->interrupt();
  }
  // The interrupted plan ends the record as cancelled before the queued cancel runs: that is the cancel succeeding.
  host_->call<BuildResult>(
      [ref = *ref](BuildEngine& engine) { return engine.cancel(ref); },
      [this, ref = *ref, planning, done = std::move(done)](BuildResult outcome) {
        const auto after = host_->summary(ref);
        if (planning && outcome.reason == BuildReason::WrongState && after && after->state == BuildState::Cancelled) {
          outcome = {};
        }
        done(std::move(outcome));
      });
  return std::nullopt;
}

std::expected<builds_wire::AttachData, InvalidBuildsArgument> BuildsService::attach(const QString& build, quint64 after,
                                                                                    const QString& client) {
  const auto ref = buildRef(build);
  if (!ref) {
    return std::unexpected(invalid("build id"));
  }
  builds_wire::AttachData data{.result = {}, .next_seq = after, .dropped = 0, .lines = {}, .live = false};
  if (host_ == nullptr) {
    data.result = unavailable();
    return data;
  }
  auto lines = host_->attach(*ref, after);
  if (!lines) {
    data.result = reasonResult(BuildReason::UnknownBuild);
    return data;
  }
  if (!client.isEmpty() && lines->live) {
    attached_[build].insert(client);
  }
  data.next_seq = lines->next_seq;
  data.dropped = lines->dropped;
  data.lines = std::move(lines->lines);
  data.live = lines->live;
  return data;
}

BuildsService::Refusal BuildsService::detach(const QString& build, const QString& client) {
  if (!buildRef(build)) {
    return invalid("build id");
  }
  if (const auto found = attached_.find(build); found != attached_.end()) {
    found->second.erase(client);
    if (found->second.empty()) {
      attached_.erase(found);
    }
  }
  return std::nullopt;
}

void BuildsService::clientLeft(const QString& client) {
  if (host_ != nullptr) {
    host_->installCallerLeft(client.toStdString());
  }
  for (auto it = attached_.begin(); it != attached_.end();) {
    it->second.erase(client);
    it = it->second.empty() ? attached_.erase(it) : std::next(it);
  }
}

std::set<QString> BuildsService::attachedClients() const {
  std::set<QString> clients;
  for (const auto& [build, names] : attached_) {
    clients.insert(names.begin(), names.end());
  }
  return clients;
}

std::vector<BuildSummary> BuildsService::list() const {
  if (host_ == nullptr) {
    return {};
  }
  // The members of an open batch are shown by the batch (DESIGN 5.1).
  auto builds = host_->summaries();
  std::erase_if(builds, [this](const BuildSummary& summary) { return batchMember(*host_, summary.id); });
  return builds;
}

std::expected<builds_wire::ArtifactsData, InvalidBuildsArgument> BuildsService::artifacts(const QString& build) const {
  const auto ref = buildRef(build);
  if (!ref) {
    return std::unexpected(invalid("build id"));
  }
  if (host_ == nullptr) {
    return builds_wire::ArtifactsData{.result = unavailable(), .outputs = {}};
  }
  const auto summary = host_->summary(*ref);
  if (!summary) {
    return builds_wire::ArtifactsData{.result = reasonResult(BuildReason::UnknownBuild), .outputs = {}};
  }
  auto outputs = host_->outputs(*ref);
  if (!outputs) {
    return builds_wire::ArtifactsData{.result = reasonResult(BuildReason::WrongState), .outputs = {}};
  }
  return builds_wire::ArtifactsData{.result = {}, .outputs = std::move(*outputs)};
}

BuildsService::Refusal BuildsService::beginInstall(const QString& build, const QStringList& selected,
                                                   const QString& caller, Sink<BeginInstallOutcome> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  std::vector<std::string> names;
  names.reserve(static_cast<std::size_t>(selected.size()));
  for (const QString& name : selected) {
    names.push_back(name.toStdString());
    if (!holonight_packages_domain::isValidBuildPackageName(names.back())) {
      return invalid("package name");
    }
  }
  if (host_ == nullptr) {
    done({.result = unavailable(), .files = {}});
    return std::nullopt;
  }
  if (batchMember(*host_, *ref)) {
    done({.result = reasonResult(BuildReason::BatchMember), .files = {}});
    return std::nullopt;
  }
  host_->call<BeginInstallOutcome>(
      [ref = *ref, names = std::move(names), caller = caller.toStdString()](BuildEngine& engine) {
        BeginInstallReply reply = engine.beginInstall(ref, names, caller);
        BeginInstallOutcome outcome{.result = std::move(reply.result), .files = {}};
        for (const auto& opened : reply.files) {
          // QDBusUnixFileDescriptor duplicates the descriptor; the engine's copy closes with the reply.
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

BuildsService::Refusal BuildsService::endInstall(const QString& build, const QString& outcome, const QString& caller,
                                                 Sink<BuildResult> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (!outcomes().contains(outcome)) {
    return invalid("outcome");
  }
  if (host_ == nullptr) {
    done(unavailable());
    return std::nullopt;
  }
  if (batchMember(*host_, *ref)) {
    done(reasonResult(BuildReason::BatchMember));
    return std::nullopt;
  }
  host_->call<BuildResult>(
      [ref = *ref, installed = outcome == u"installed", unknown = outcome == u"unknown",
       caller = caller.toStdString()](BuildEngine& engine) {
        return engine.endInstall(ref, installed, unknown ? BuildReason::InstallOutcomeUnknown : BuildReason::None,
                                 caller);
      },
      std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::discard(const QString& build, Sink<BuildResult> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done(unavailable());
    return std::nullopt;
  }
  if (batchMember(*host_, *ref)) {
    done(reasonResult(BuildReason::BatchMember));
    return std::nullopt;
  }
  host_->call<BuildResult>([ref = *ref](BuildEngine& engine) { return engine.discard(ref); }, std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::cleanup(const QString& build, Sink<std::vector<std::string>> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done({});
    return std::nullopt;
  }
  host_->call<std::vector<std::string>>([ref = *ref](BuildEngine& engine) { return engine.cleanup(ref); },
                                        std::move(done));
  return std::nullopt;
}

BuildsService::Refusal BuildsService::dismissCleanup(const QString& build, Sink<bool> done) {
  const auto ref = buildRef(build);
  if (!ref) {
    return invalid("build id");
  }
  if (host_ == nullptr) {
    done(true);
    return std::nullopt;
  }
  host_->call<bool>(
      [ref = *ref](BuildEngine& engine) {
        engine.dismissCleanup(ref);
        return true;
      },
      std::move(done));
  return std::nullopt;
}
