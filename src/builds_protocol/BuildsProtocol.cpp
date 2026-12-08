#include "BuildsProtocol.h"

#include <QDBusMetaType>
#include <QStringList>

#include <utility>

namespace builds_wire {

using holonight_packages_domain::BuildLogLine;
using holonight_packages_domain::BuildOutput;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildSummary;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::ReviewFileInfo;

namespace {

QString qs(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }
std::string ss(const QString& text) { return text.toStdString(); }

template <typename T>
void writeList(QDBusArgument& argument, const QList<T>& values) {
  argument.beginArray(QMetaType::fromType<T>());
  for (const T& value : values) {
    argument << value;
  }
  argument.endArray();
}

// A complex argument: a QDBusArgument when it came from the bus, the registered type when it stayed in-process.
template <typename T>
std::optional<T> complexArgument(const QVariant& value) {
  if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
    const auto argument = value.value<QDBusArgument>();
    if (argument.currentSignature() != QDBusMetaType::typeToSignature(QMetaType::fromType<T>())) {
      return std::nullopt;
    }
    return qdbus_cast<T>(argument);
  }
  if (value.metaType() == QMetaType::fromType<T>()) {
    return value.value<T>();
  }
  return std::nullopt;
}

// A basic argument of exactly type T.
template <typename T>
std::optional<T> basicArgument(const QVariant& value) {
  if (value.metaType() != QMetaType::fromType<T>()) {
    return std::nullopt;
  }
  return value.value<T>();
}

std::unexpected<WireError> malformed(const char* what) {
  return std::unexpected(std::string("malformed reply: ") + what);
}

template <typename Wire>
auto listToWire(const auto& values) {
  QList<Wire> list;
  list.reserve(static_cast<qsizetype>(values.size()));
  for (const auto& value : values) {
    list.push_back(toWire(value));
  }
  return list;
}

// Decodes a list of wire records; nullopt when any record is invalid.
template <typename Domain, typename Wire>
std::optional<std::vector<Domain>> listFromWire(const QList<Wire>& list) {
  std::vector<Domain> values;
  values.reserve(static_cast<std::size_t>(list.size()));
  for (const Wire& wire : list) {
    auto value = fromWire(wire);
    if constexpr (requires { value.has_value(); }) {
      if (!value) {
        return std::nullopt;
      }
      values.push_back(std::move(*value));
    } else {
      values.push_back(std::move(value));
    }
  }
  return values;
}

QStringList toStringList(const std::vector<std::string>& names) {
  QStringList list;
  list.reserve(static_cast<qsizetype>(names.size()));
  for (const std::string& name : names) {
    list.push_back(qs(name));
  }
  return list;
}

std::vector<std::string> fromStringList(const QStringList& list) {
  std::vector<std::string> names;
  names.reserve(static_cast<std::size_t>(list.size()));
  for (const QString& name : list) {
    names.push_back(ss(name));
  }
  return names;
}

BuildReason reasonOf(const QString& code) {
  if (code.isEmpty()) {
    return BuildReason::None;
  }
  return holonight_packages_domain::parseBuildReason(ss(code)).value_or(BuildReason::BuildFailed);
}

std::optional<BuildResult> resultArgument(const QVariant& value) {
  const auto wire = complexArgument<ResultWire>(value);
  return wire ? std::optional<BuildResult>(fromWire(*wire)) : std::nullopt;
}

}  // namespace

QDBusArgument& operator<<(QDBusArgument& argument, const ResultWire& value) {
  argument.beginStructure();
  argument << value.code << value.text;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, ResultWire& value) {
  argument.beginStructure();
  argument >> value.code >> value.text;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const SummaryWire& value) {
  argument.beginStructure();
  argument << value.id << value.pkgbase << value.pkgname << value.kind << value.state << value.reason
           << value.reason_text << value.commit << value.approved << value.started_at << value.ended_at;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, SummaryWire& value) {
  argument.beginStructure();
  argument >> value.id >> value.pkgbase >> value.pkgname >> value.kind >> value.state >> value.reason >>
      value.reason_text >> value.commit >> value.approved >> value.started_at >> value.ended_at;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const DependencyWire& value) {
  argument.beginStructure();
  argument << value.text << value.kind << value.klass << value.repository << value.target;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, DependencyWire& value) {
  argument.beginStructure();
  argument >> value.text >> value.kind >> value.klass >> value.repository >> value.target;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const OutputWire& value) {
  argument.beginStructure();
  argument << value.pkgname << value.version << value.arch << value.kind << value.preselected << value.installed
           << value.size;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, OutputWire& value) {
  argument.beginStructure();
  argument >> value.pkgname >> value.version >> value.arch >> value.kind >> value.preselected >> value.installed >>
      value.size;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const ReviewFileWire& value) {
  argument.beginStructure();
  argument << value.path << value.kind << value.change << value.size << value.sha256 << value.detail;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, ReviewFileWire& value) {
  argument.beginStructure();
  argument >> value.path >> value.kind >> value.change >> value.size >> value.sha256 >> value.detail;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const LogLineWire& value) {
  argument.beginStructure();
  argument << value.sequence << value.text;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, LogLineWire& value) {
  argument.beginStructure();
  argument >> value.sequence >> value.text;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const ArtifactFileWire& value) {
  argument.beginStructure();
  argument << value.pkgname << value.pkgbase << value.version << value.arch << value.sha256 << value.descriptor;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, ArtifactFileWire& value) {
  argument.beginStructure();
  argument >> value.pkgname >> value.pkgbase >> value.version >> value.arch >> value.sha256 >> value.descriptor;
  argument.endStructure();
  return argument;
}

void registerBuildsWireTypes() {
  static const bool registered = [] {
    qDBusRegisterMetaType<ResultWire>();
    qDBusRegisterMetaType<SummaryWire>();
    qDBusRegisterMetaType<QList<SummaryWire>>();
    qDBusRegisterMetaType<DependencyWire>();
    qDBusRegisterMetaType<QList<DependencyWire>>();
    qDBusRegisterMetaType<OutputWire>();
    qDBusRegisterMetaType<QList<OutputWire>>();
    qDBusRegisterMetaType<ReviewFileWire>();
    qDBusRegisterMetaType<QList<ReviewFileWire>>();
    qDBusRegisterMetaType<LogLineWire>();
    qDBusRegisterMetaType<QList<LogLineWire>>();
    qDBusRegisterMetaType<ArtifactFileWire>();
    qDBusRegisterMetaType<QList<ArtifactFileWire>>();
    return true;
  }();
  (void)registered;
}

ResultWire toWire(const BuildResult& result) {
  return {.code = qs(holonight_packages_domain::buildReasonName(result.reason)), .text = qs(result.text)};
}

SummaryWire toWire(const BuildSummary& summary) {
  return {
      .id = qs(summary.id),
      .pkgbase = qs(summary.pkgbase),
      .pkgname = qs(summary.pkgname),
      .kind = qs(holonight_packages_domain::buildKindName(summary.kind)),
      .state = qs(holonight_packages_domain::buildStateName(summary.state)),
      .reason = qs(holonight_packages_domain::buildReasonName(summary.reason)),
      .reason_text = qs(summary.reason_text),
      .commit = qs(summary.commit),
      .approved = summary.approved,
      .started_at = summary.started_at,
      .ended_at = summary.ended_at,
  };
}

DependencyWire toWire(const DependencyEntry& dependency) {
  return {
      .text = qs(dependency.text),
      .kind = qs(holonight_packages_domain::dependencyKindName(dependency.kind)),
      .klass = qs(holonight_packages_domain::dependencyClassName(dependency.klass)),
      .repository = qs(dependency.repository),
      .target = qs(dependency.target),
  };
}

OutputWire toWire(const BuildOutput& output) {
  return {
      .pkgname = qs(output.pkgname),
      .version = qs(output.version),
      .arch = qs(output.arch),
      .kind = qs(holonight_packages_domain::outputKindName(output.kind)),
      .preselected = output.preselected,
      .installed = output.installed,
      .size = output.size,
  };
}

ReviewFileWire toWire(const ReviewFileInfo& file) {
  return {
      .path = qs(file.path),
      .kind = qs(file.kind),
      .change = qs(file.change),
      .size = file.size,
      .sha256 = qs(file.sha256),
      .detail = qs(file.detail),
  };
}

LogLineWire toWire(const BuildLogLine& line) { return {.sequence = line.sequence, .text = qs(line.text)}; }

BuildResult fromWire(const ResultWire& wire) { return {.reason = reasonOf(wire.code), .text = ss(wire.text)}; }

std::optional<BuildSummary> fromWire(const SummaryWire& wire) {
  const auto kind = holonight_packages_domain::parseBuildKind(ss(wire.kind));
  const auto state = holonight_packages_domain::parseBuildState(ss(wire.state));
  if (!kind || !state) {
    return std::nullopt;
  }
  return BuildSummary{
      .id = ss(wire.id),
      .pkgbase = ss(wire.pkgbase),
      .pkgname = ss(wire.pkgname),
      .kind = *kind,
      .state = *state,
      .reason = reasonOf(wire.reason),
      .reason_text = ss(wire.reason_text),
      .commit = ss(wire.commit),
      .approved = wire.approved,
      .started_at = wire.started_at,
      .ended_at = wire.ended_at,
  };
}

std::optional<DependencyEntry> fromWire(const DependencyWire& wire) {
  const auto kind = holonight_packages_domain::parseDependencyKind(ss(wire.kind));
  const auto klass = holonight_packages_domain::parseDependencyClass(ss(wire.klass));
  if (!kind || !klass) {
    return std::nullopt;
  }
  const std::string text = ss(wire.text);
  return DependencyEntry{
      .text = text,
      .name = text.substr(0, text.find_first_of("<>=")),
      .kind = *kind,
      .klass = *klass,
      .repository = ss(wire.repository),
      .target = ss(wire.target),
  };
}

std::optional<BuildOutput> fromWire(const OutputWire& wire) {
  const auto kind = holonight_packages_domain::parseOutputKind(ss(wire.kind));
  if (!kind) {
    return std::nullopt;
  }
  return BuildOutput{
      .pkgname = ss(wire.pkgname),
      .version = ss(wire.version),
      .arch = ss(wire.arch),
      .kind = *kind,
      .preselected = wire.preselected,
      .installed = wire.installed,
      .size = wire.size,
  };
}

ReviewFileInfo fromWire(const ReviewFileWire& wire) {
  return {
      .path = ss(wire.path),
      .kind = ss(wire.kind),
      .change = ss(wire.change),
      .size = wire.size,
      .sha256 = ss(wire.sha256),
      .detail = ss(wire.detail),
  };
}

BuildLogLine fromWire(const LogLineWire& wire) { return {.sequence = wire.sequence, .text = ss(wire.text)}; }

QVariantList planArguments(const PlanReplyData& reply) {
  registerBuildsWireTypes();
  return {
      QVariant::fromValue(toWire(reply.result)),
      QVariant::fromValue(toWire(reply.summary)),
      qs(holonight_packages_domain::reviewKindName(reply.review_kind)),
      qs(reply.baseline),
      QVariant::fromValue(listToWire<DependencyWire>(reply.dependencies)),
      QVariant::fromValue(listToWire<OutputWire>(reply.outputs)),
      toStringList(reply.missing_official),
  };
}

QVariantList reviewFilesArguments(const ReviewFilesData& reply) {
  registerBuildsWireTypes();
  return {QVariant::fromValue(toWire(reply.result)), QVariant::fromValue(listToWire<ReviewFileWire>(reply.files))};
}

QVariantList reviewTextArguments(const ReviewTextData& reply) {
  registerBuildsWireTypes();
  return {
      QVariant::fromValue(toWire(reply.result)),
      qs(reply.text),
      reply.truncated,
      QVariant::fromValue(static_cast<qulonglong>(reply.total)),
  };
}

QVariantList resultArguments(const BuildResult& result) {
  registerBuildsWireTypes();
  return {QVariant::fromValue(toWire(result))};
}

QVariantList attachArguments(const AttachData& reply) {
  registerBuildsWireTypes();
  return {
      QVariant::fromValue(toWire(reply.result)),
      QVariant::fromValue(static_cast<qulonglong>(reply.next_seq)),
      QVariant::fromValue(static_cast<uint>(reply.dropped)),
      QVariant::fromValue(listToWire<LogLineWire>(reply.lines)),
      reply.live,
  };
}

QVariantList listArguments(const std::vector<BuildSummary>& builds) {
  registerBuildsWireTypes();
  return {QVariant::fromValue(listToWire<SummaryWire>(builds))};
}

QVariantList artifactsArguments(const ArtifactsData& reply) {
  registerBuildsWireTypes();
  return {QVariant::fromValue(toWire(reply.result)), QVariant::fromValue(listToWire<OutputWire>(reply.outputs))};
}

QVariantList beginInstallArguments(const BuildResult& result, const QList<ArtifactFileWire>& files) {
  registerBuildsWireTypes();
  return {QVariant::fromValue(toWire(result)), QVariant::fromValue(files)};
}

QVariantList namesArguments(const std::vector<std::string>& names) { return {toStringList(names)}; }

QVariantList stateChangedArguments(const StateChangedData& change) {
  return {
      qs(change.build),
      qs(holonight_packages_domain::buildStateName(change.state)),
      qs(holonight_packages_domain::buildReasonName(change.reason)),
      qs(change.reason_text),
  };
}

QVariantList logLineArguments(const LogLineData& line) {
  return {qs(line.build), QVariant::fromValue(static_cast<qulonglong>(line.line.sequence)), qs(line.line.text)};
}

std::expected<PlanReplyData, WireError> planFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 7) {
    return malformed("Plan argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto summary = complexArgument<SummaryWire>(arguments[1]);
  const auto review = basicArgument<QString>(arguments[2]);
  const auto baseline = basicArgument<QString>(arguments[3]);
  const auto dependencies = complexArgument<QList<DependencyWire>>(arguments[4]);
  const auto outputs = complexArgument<QList<OutputWire>>(arguments[5]);
  const auto missing = basicArgument<QStringList>(arguments[6]);
  if (!result || !summary || !review || !baseline || !dependencies || !outputs || !missing) {
    return malformed("Plan signature");
  }
  const auto decodedSummary = fromWire(*summary);
  const auto reviewKind = holonight_packages_domain::parseReviewKind(ss(*review));
  auto decodedDependencies = listFromWire<DependencyEntry>(*dependencies);
  auto decodedOutputs = listFromWire<BuildOutput>(*outputs);
  if (!decodedSummary || !reviewKind || !decodedDependencies || !decodedOutputs) {
    return malformed("Plan value");
  }
  return PlanReplyData{
      .result = *result,
      .summary = *decodedSummary,
      .review_kind = *reviewKind,
      .baseline = ss(*baseline),
      .dependencies = std::move(*decodedDependencies),
      .outputs = std::move(*decodedOutputs),
      .missing_official = fromStringList(*missing),
  };
}

std::expected<ReviewFilesData, WireError> reviewFilesFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 2) {
    return malformed("GetReviewFiles argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto files = complexArgument<QList<ReviewFileWire>>(arguments[1]);
  if (!result || !files) {
    return malformed("GetReviewFiles signature");
  }
  auto decoded = listFromWire<ReviewFileInfo>(*files);
  return ReviewFilesData{.result = *result, .files = std::move(*decoded)};
}

std::expected<ReviewTextData, WireError> reviewTextFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 4) {
    return malformed("GetReviewText argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto text = basicArgument<QString>(arguments[1]);
  const auto truncated = basicArgument<bool>(arguments[2]);
  const auto total = basicArgument<qulonglong>(arguments[3]);
  if (!result || !text || !truncated || !total) {
    return malformed("GetReviewText signature");
  }
  return ReviewTextData{.result = *result, .text = ss(*text), .truncated = *truncated, .total = *total};
}

std::expected<BuildResult, WireError> resultFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 1) {
    return malformed("result argument count");
  }
  const auto result = resultArgument(arguments[0]);
  if (!result) {
    return malformed("result signature");
  }
  return *result;
}

std::expected<AttachData, WireError> attachFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 5) {
    return malformed("Attach argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto next = basicArgument<qulonglong>(arguments[1]);
  const auto dropped = basicArgument<uint>(arguments[2]);
  const auto lines = complexArgument<QList<LogLineWire>>(arguments[3]);
  const auto live = basicArgument<bool>(arguments[4]);
  if (!result || !next || !dropped || !lines || !live) {
    return malformed("Attach signature");
  }
  auto decoded = listFromWire<BuildLogLine>(*lines);
  return AttachData{
      .result = *result,
      .next_seq = *next,
      .dropped = *dropped,
      .lines = std::move(*decoded),
      .live = *live,
  };
}

std::expected<std::vector<BuildSummary>, WireError> listFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 1) {
    return malformed("ListBuilds argument count");
  }
  const auto builds = complexArgument<QList<SummaryWire>>(arguments[0]);
  if (!builds) {
    return malformed("ListBuilds signature");
  }
  auto decoded = listFromWire<BuildSummary>(*builds);
  if (!decoded) {
    return malformed("ListBuilds value");
  }
  return std::move(*decoded);
}

std::expected<ArtifactsData, WireError> artifactsFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 2) {
    return malformed("GetArtifacts argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto outputs = complexArgument<QList<OutputWire>>(arguments[1]);
  if (!result || !outputs) {
    return malformed("GetArtifacts signature");
  }
  auto decoded = listFromWire<BuildOutput>(*outputs);
  if (!decoded) {
    return malformed("GetArtifacts value");
  }
  return ArtifactsData{.result = *result, .outputs = std::move(*decoded)};
}

std::expected<BeginInstallData, WireError> beginInstallFromArguments(const QVariantList& arguments) {
  registerBuildsWireTypes();
  if (arguments.size() != 2) {
    return malformed("BeginInstall argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto files = complexArgument<QList<ArtifactFileWire>>(arguments[1]);
  if (!result || !files) {
    return malformed("BeginInstall signature");
  }
  BeginInstallData data{.result = *result, .files = {}};
  data.files.reserve(static_cast<std::size_t>(files->size()));
  for (const ArtifactFileWire& file : *files) {
    data.files.push_back(ArtifactDescriptor{
        .pkgname = ss(file.pkgname),
        .pkgbase = ss(file.pkgbase),
        .version = ss(file.version),
        .arch = ss(file.arch),
        .sha256 = ss(file.sha256),
        .descriptor = file.descriptor,
    });
  }
  return data;
}

std::expected<std::vector<std::string>, WireError> namesFromArguments(const QVariantList& arguments) {
  if (arguments.size() != 1) {
    return malformed("names argument count");
  }
  const auto names = basicArgument<QStringList>(arguments[0]);
  if (!names) {
    return malformed("names signature");
  }
  return fromStringList(*names);
}

std::expected<StateChangedData, WireError> stateChangedFromArguments(const QVariantList& arguments) {
  if (arguments.size() != 4) {
    return malformed("StateChanged argument count");
  }
  const auto build = basicArgument<QString>(arguments[0]);
  const auto state = basicArgument<QString>(arguments[1]);
  const auto reason = basicArgument<QString>(arguments[2]);
  const auto text = basicArgument<QString>(arguments[3]);
  if (!build || !state || !reason || !text) {
    return malformed("StateChanged signature");
  }
  const auto parsed = holonight_packages_domain::parseBuildState(ss(*state));
  if (!parsed) {
    return malformed("StateChanged state");
  }
  return StateChangedData{.build = ss(*build), .state = *parsed, .reason = reasonOf(*reason), .reason_text = ss(*text)};
}

std::expected<LogLineData, WireError> logLineFromArguments(const QVariantList& arguments) {
  if (arguments.size() != 3) {
    return malformed("LogLine argument count");
  }
  const auto build = basicArgument<QString>(arguments[0]);
  const auto sequence = basicArgument<qulonglong>(arguments[1]);
  const auto text = basicArgument<QString>(arguments[2]);
  if (!build || !sequence || !text) {
    return malformed("LogLine signature");
  }
  return LogLineData{.build = ss(*build), .line = {.sequence = *sequence, .text = ss(*text)}};
}

}  // namespace builds_wire
