#include "HelperWire.h"

#include <QVariant>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

namespace helper_wire {

namespace {

using holonight_packages_domain::ChangedPackage;
using holonight_packages_domain::ChangeKind;
using holonight_packages_domain::ExecuteReply;
using holonight_packages_domain::ExecutionResult;
using holonight_packages_domain::NeedsDecisionChoice;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlannedChange;
using holonight_packages_domain::PreparedPlan;
using holonight_packages_domain::ServiceError;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;

constexpr const char* kStatusSignature = "(sasa(ssas))";
constexpr const char* kPreviewSignature = "(sa(sssss)a(sssss)a(sssss)a(sb)x)";
constexpr const char* kResultSignature = "(s(sasa(ssas))a(ssss)as)";
constexpr const char* kUpgradePreviewSignature = "(a(ssss)a(sssss)a(sss)a(ss)bastxx)";

ServiceError noReply() { return ServiceError{.kind = ServiceError::Kind::NoReply, .failure = {}}; }

std::string s(const QString& value) { return value.toStdString(); }

// Extracts T from either a ready value (in-process messages) or a demarshalled QDBusArgument, checking the signature
// so that a reply of another shape is rejected instead of misread.
template <typename T>
bool extract(const QVariant& variant, const char* signature, T& out) {
  if (variant.metaType() == QMetaType::fromType<T>()) {
    out = variant.value<T>();
    return true;
  }
  if (variant.metaType() != QMetaType::fromType<QDBusArgument>()) {
    return false;
  }
  const auto argument = variant.value<QDBusArgument>();
  if (argument.currentSignature() != QLatin1String(signature)) {
    return false;
  }
  argument >> out;
  return true;
}

bool extractString(const QVariant& variant, QString& out) {
  if (variant.metaType() != QMetaType::fromType<QString>()) {
    return false;
  }
  out = variant.toString();
  return true;
}

TransactionFailure toFailure(const StatusWire& status) {
  const auto code = holonight_packages_domain::parseTransactionErrorCode(s(status.code));
  if (!code) {
    // An unknown code never reaches the user: it is an internal error without names (REQ-F-047).
    return TransactionFailure{.code = TransactionErrorCode::InternalError, .names = {}, .choices = {}};
  }
  TransactionFailure failure{.code = *code, .names = {}, .choices = {}};
  for (const QString& name : status.names) {
    failure.names.push_back(s(name));
  }
  for (const ChoiceWire& choice : status.choices) {
    NeedsDecisionChoice::Kind kind = NeedsDecisionChoice::Kind::Provider;
    if (choice.kind == QLatin1String("conflict")) {
      kind = NeedsDecisionChoice::Kind::Conflict;
    } else if (choice.kind == QLatin1String("replace")) {
      kind = NeedsDecisionChoice::Kind::Replace;
    }
    NeedsDecisionChoice decoded{.kind = kind, .subject = s(choice.subject), .candidates = {}};
    for (const QString& candidate : choice.candidates) {
      decoded.candidates.push_back(s(candidate));
    }
    failure.choices.push_back(std::move(decoded));
  }
  return failure;
}

ServiceError refusal(const StatusWire& status) {
  return ServiceError{.kind = ServiceError::Kind::Refused, .failure = toFailure(status)};
}

PlannedChange toChange(const PlanItemWire& item, ChangeKind kind) {
  return PlannedChange{
      .name = s(item.name),
      .kind = kind,
      .old_version = s(item.old_version),
      .new_version = s(item.new_version),
      .repository = s(item.repository),
      .download_bytes = 0,
  };
}

bool replyIsUsable(const QDBusMessage& reply, qsizetype argument_count) {
  return reply.type() == QDBusMessage::ReplyMessage && reply.arguments().size() == argument_count;
}

}  // namespace

holonight_packages_domain::PrepareReply decodePrepareReply(const QDBusMessage& reply,
                                                           std::string_view expected_action) {
  if (reply.type() == QDBusMessage::ErrorMessage) {
    return std::unexpected(classifyBusError(QDBusError(reply)));
  }
  if (!replyIsUsable(reply, 3)) {
    return std::unexpected(noReply());
  }
  const QVariantList arguments = reply.arguments();
  StatusWire status;
  QString plan_id;
  PreviewWire preview;
  if (!extract(arguments.at(0), kStatusSignature, status) || !extractString(arguments.at(1), plan_id) ||
      !extract(arguments.at(2), kPreviewSignature, preview)) {
    return std::unexpected(noReply());
  }
  if (!status.code.isEmpty()) {
    return std::unexpected(refusal(status));
  }
  if (plan_id.isEmpty() || s(preview.action) != expected_action) {
    return std::unexpected(noReply());
  }
  holonight_packages_domain::ResolvedPlan plan;
  if (preview.action == QLatin1String("remove")) {
    plan.action = PlanAction::Remove;
  } else if (preview.action == QLatin1String("install_local")) {
    plan.action = PlanAction::InstallLocal;
  } else {
    plan.action = PlanAction::Install;
  }
  for (const PlanItemWire& item : preview.targets) {
    plan.changes.push_back(toChange(item, ChangeKind::Target));
  }
  for (const PlanItemWire& item : preview.dependencies) {
    plan.changes.push_back(toChange(item, ChangeKind::Dependency));
  }
  for (const PlanItemWire& item : preview.orphans) {
    plan.changes.push_back(toChange(item, ChangeKind::Orphan));
  }
  for (const HookItemWire& hook : preview.hooks) {
    plan.hooks.push_back(holonight_packages_domain::HookPreview{.name = s(hook.name), .conditional = hook.conditional});
  }
  return PreparedPlan{
      .plan_id = s(plan_id),
      .plan = std::move(plan),
      .expires_at = std::chrono::system_clock::time_point{std::chrono::seconds{preview.expires_at}},
  };
}

holonight_packages_domain::PrepareReply decodePrepareUpgradeReply(const QDBusMessage& reply) {
  if (reply.type() == QDBusMessage::ErrorMessage) {
    return std::unexpected(classifyBusError(QDBusError(reply)));
  }
  if (!replyIsUsable(reply, 3)) {
    return std::unexpected(noReply());
  }
  const QVariantList arguments = reply.arguments();
  StatusWire status;
  QString plan_id;
  UpgradePreviewWire preview;
  if (!extract(arguments.at(0), kStatusSignature, status) || !extractString(arguments.at(1), plan_id) ||
      !extract(arguments.at(2), kUpgradePreviewSignature, preview)) {
    return std::unexpected(noReply());
  }
  if (!status.code.isEmpty()) {
    return std::unexpected(refusal(status));
  }
  if (plan_id.isEmpty()) {
    return std::unexpected(noReply());
  }
  holonight_packages_domain::UpgradeDetail detail;
  for (const UpgradeItemWire& item : preview.upgrades) {
    detail.upgrades.push_back({
        .name = s(item.name),
        .old_version = s(item.old_version),
        .new_version = s(item.new_version),
        .repository = s(item.repository),
    });
  }
  for (const ReplacementWire& item : preview.replacements) {
    detail.replacements.push_back({
        .old_name = s(item.old_name),
        .old_version = s(item.old_version),
        .new_name = s(item.new_name),
        .new_version = s(item.new_version),
        .repository = s(item.repository),
    });
  }
  for (const NewDependencyWire& item : preview.new_dependencies) {
    detail.new_dependencies.push_back({
        .name = s(item.name),
        .version = s(item.version),
        .repository = s(item.repository),
    });
  }
  for (const HeldBackWire& item : preview.held_back) {
    detail.held_back.push_back({.name = s(item.name), .installed_version = s(item.installed_version)});
  }
  // The keyring list is the flag: a set flag without packages, or packages without the flag, is not trusted.
  if (preview.keyring == preview.keyring_packages.isEmpty()) {
    return std::unexpected(noReply());
  }
  for (const QString& name : preview.keyring_packages) {
    detail.keyring_packages.push_back(s(name));
  }
  detail.download_bytes = preview.download_bytes;
  detail.size_change_bytes = preview.size_change_bytes;
  holonight_packages_domain::ResolvedPlan plan;
  plan.action = PlanAction::Upgrade;
  plan.upgrade = std::move(detail);
  return PreparedPlan{
      .plan_id = s(plan_id),
      .plan = std::move(plan),
      .expires_at = std::chrono::system_clock::time_point{std::chrono::seconds{preview.expires_at}},
  };
}

holonight_packages_domain::VersionReply decodeProtocolVersionReply(const QDBusMessage& reply) {
  if (reply.type() == QDBusMessage::ErrorMessage) {
    return std::unexpected(classifyBusError(QDBusError(reply)));
  }
  if (!replyIsUsable(reply, 1)) {
    return std::unexpected(noReply());
  }
  const QVariant value = reply.arguments().at(0).value<QDBusVariant>().variant();
  if (value.metaType() != QMetaType::fromType<uint>()) {
    return std::unexpected(noReply());
  }
  return static_cast<std::uint32_t>(value.toUInt());
}

ExecuteReply decodeExecuteReply(const QDBusMessage& reply) {
  if (reply.type() == QDBusMessage::ErrorMessage) {
    return std::unexpected(classifyBusError(QDBusError(reply)));
  }
  if (!replyIsUsable(reply, 1)) {
    return std::unexpected(noReply());
  }
  ResultWire wire;
  if (!extract(reply.arguments().at(0), kResultSignature, wire)) {
    return std::unexpected(noReply());
  }
  ExecutionResult result;
  const auto outcome = holonight_packages_domain::parseExecutionOutcome(s(wire.outcome));
  if (!outcome) {
    return ExecutionResult::failed(TransactionErrorCode::InternalError);
  }
  result.outcome = *outcome;
  if (*outcome == holonight_packages_domain::ExecutionOutcome::Failed) {
    result.failure = wire.status.code.isEmpty()
                         ? TransactionFailure{.code = TransactionErrorCode::InternalError, .names = {}, .choices = {}}
                         : toFailure(wire.status);
  }
  for (const ChangeWire& change : wire.changed) {
    const auto action = holonight_packages_domain::parseChangeAction(s(change.action));
    if (!action) {
      return std::unexpected(noReply());  // never drop a change silently
    }
    result.changed.push_back(ChangedPackage{
        .name = s(change.name),
        .action = *action,
        .old_version = s(change.old_version),
        .new_version = s(change.new_version),
    });
  }
  for (const QString& warning : wire.warnings) {
    if (const auto token = holonight_packages_domain::parseWarningToken(s(warning))) {
      result.warnings.push_back(*token);
    }
  }
  return result;
}

holonight_packages_domain::CancelReply decodeCancelReply(const QDBusMessage& reply) {
  if (reply.type() == QDBusMessage::ErrorMessage) {
    return std::unexpected(classifyBusError(QDBusError(reply)));
  }
  if (!replyIsUsable(reply, 1)) {
    return std::unexpected(noReply());
  }
  StatusWire status;
  if (!extract(reply.arguments().at(0), kStatusSignature, status)) {
    return std::unexpected(noReply());
  }
  if (!status.code.isEmpty()) {
    return std::unexpected(refusal(status));
  }
  return {};
}

holonight_packages_domain::TotalsReply decodeTotalsReply(const QDBusMessage& reply) {
  if (reply.type() == QDBusMessage::ErrorMessage) {
    return std::unexpected(classifyBusError(QDBusError(reply)));
  }
  // t and x demarshal to qulonglong and qlonglong; any other type is a reply of another shape.
  if (!replyIsUsable(reply, 3) || reply.arguments().at(1).typeId() != QMetaType::ULongLong ||
      reply.arguments().at(2).typeId() != QMetaType::LongLong) {
    return std::unexpected(noReply());
  }
  StatusWire status;
  if (!extract(reply.arguments().at(0), kStatusSignature, status)) {
    return std::unexpected(noReply());
  }
  if (!status.code.isEmpty()) {
    return std::unexpected(refusal(status));
  }
  return holonight_packages_domain::PlanTotals{
      .download_bytes = reply.arguments().at(1).toULongLong(),
      .installed_size_change = reply.arguments().at(2).toLongLong(),
  };
}

std::optional<holonight_packages_domain::ProgressUpdate> decodeProgress(const QString& phase, uint current, uint total,
                                                                        const QString& item) {
  const auto parsed = holonight_packages_domain::parseProgressPhase(s(phase));
  if (!parsed) {
    return std::nullopt;
  }
  return holonight_packages_domain::ProgressUpdate{
      .phase = *parsed,
      .current = current,
      .total = total,
      .item = s(item),
  };
}

holonight_packages_domain::ServiceError classifyBusError(const QDBusError& error) {
  const QString name = error.name();
  if (error.type() == QDBusError::ServiceUnknown || error.type() == QDBusError::NoServer ||
      name == QLatin1String("org.freedesktop.DBus.Error.NameHasNoOwner") ||
      name.startsWith(QLatin1String("org.freedesktop.DBus.Error.Spawn."))) {
    return ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}};
  }
  switch (error.type()) {
    case QDBusError::NoReply:
    case QDBusError::Timeout:
    case QDBusError::TimedOut:
    case QDBusError::Disconnected:
      return noReply();
    default:
      break;
  }
  return ServiceError{.kind = ServiceError::Kind::Rejected, .failure = {}};
}

std::optional<holonight_packages_domain::ExecutionFacts> decodeExecutionFacts(const ExecutionFactsWire& wire) {
  if (wire.version != kExecutionFactsVersion) {
    return std::nullopt;
  }
  holonight_packages_domain::ExecutionFacts facts;
  facts.reported = true;
  facts.commit_started = wire.commit_started;
  for (const QString& path : wire.pacnew.first(std::min(wire.pacnew.size(), kMaxExecutionFacts))) {
    facts.pacnew.push_back(path.toStdString());
  }
  for (const QString& path : wire.pacsave.first(std::min(wire.pacsave.size(), kMaxExecutionFacts))) {
    facts.pacsave.push_back(path.toStdString());
  }
  for (const auto& hook : wire.failed_hooks.first(std::min(wire.failed_hooks.size(), kMaxExecutionFacts))) {
    facts.failed_hooks.push_back({.name = hook.name.toStdString(), .file_path = hook.file.toStdString()});
  }
  for (const auto& scriptlet :
       wire.failed_scriptlets.first(std::min(wire.failed_scriptlets.size(), kMaxExecutionFacts))) {
    facts.failed_scriptlets.push_back(
        {.package = scriptlet.package.toStdString(), .operation = scriptlet.operation.toStdString()});
  }
  return facts;
}

}  // namespace helper_wire
