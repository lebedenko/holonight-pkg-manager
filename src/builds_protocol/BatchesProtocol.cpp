#include "BatchesProtocol.h"

#include <QDBusMetaType>

#include <optional>
#include <utility>

namespace batches_wire {

using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::Candidate;
using holonight_packages_domain::CandidateSummary;
using holonight_packages_domain::MemberSummary;
using holonight_packages_domain::MissingDependency;

namespace {

QString qs(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }
std::string ss(const QString& text) { return text.toStdString(); }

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

template <typename T>
void writeList(QDBusArgument& argument, const QList<T>& values) {
  argument.beginArray(QMetaType::fromType<T>());
  for (const T& value : values) {
    argument << value;
  }
  argument.endArray();
}

template <typename T>
void readList(const QDBusArgument& argument, QList<T>& values) {
  values.clear();
  argument.beginArray();
  while (!argument.atEnd()) {
    T value;
    argument >> value;
    values.push_back(std::move(value));
  }
  argument.endArray();
}

// A complex argument: a QDBusArgument from the bus, or the registered type in-process.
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

std::optional<BuildResult> resultArgument(const QVariant& value) {
  const auto wire = complexArgument<builds_wire::ResultWire>(value);
  return wire ? std::optional<BuildResult>(builds_wire::fromWire(*wire)) : std::nullopt;
}

std::optional<std::vector<BatchSummary>> batchesFromWire(const QList<BatchWire>& list) {
  std::vector<BatchSummary> batches;
  batches.reserve(static_cast<std::size_t>(list.size()));
  for (const BatchWire& wire : list) {
    auto batch = fromWire(wire);
    if (!batch) {
      return std::nullopt;
    }
    batches.push_back(std::move(*batch));
  }
  return batches;
}

void registerAll() {
  builds_wire::registerBuildsWireTypes();
  registerBatchesWireTypes();
}

}  // namespace

QDBusArgument& operator<<(QDBusArgument& argument, const CandidateWire& value) {
  argument.beginStructure();
  argument << value.pkgbase << value.pkgnames << value.installed_version << value.aur_version << value.disabled
           << value.reason << value.reason_text;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, CandidateWire& value) {
  argument.beginStructure();
  argument >> value.pkgbase >> value.pkgnames >> value.installed_version >> value.aur_version >> value.disabled >>
      value.reason >> value.reason_text;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const MemberWire& value) {
  argument.beginStructure();
  argument << value.pkgbase << value.pkgnames << value.build << value.state << value.reason << value.reason_text
           << value.installed_version << value.new_version;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, MemberWire& value) {
  argument.beginStructure();
  argument >> value.pkgbase >> value.pkgnames >> value.build >> value.state >> value.reason >> value.reason_text >>
      value.installed_version >> value.new_version;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const BatchWire& value) {
  argument.beginStructure();
  argument << value.id << value.state << value.reason << value.reason_text << value.current << value.created_at
           << value.ended_at;
  writeList(argument, value.members);
  argument << value.build_only;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, BatchWire& value) {
  argument.beginStructure();
  argument >> value.id >> value.state >> value.reason >> value.reason_text >> value.current >> value.created_at >>
      value.ended_at;
  readList(argument, value.members);
  argument >> value.build_only;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const MissingWire& value) {
  argument.beginStructure();
  argument << value.name << value.members;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, MissingWire& value) {
  argument.beginStructure();
  argument >> value.name >> value.members;
  argument.endStructure();
  return argument;
}

void registerBatchesWireTypes() {
  static const bool registered = [] {
    qDBusRegisterMetaType<CandidateWire>();
    qDBusRegisterMetaType<QList<CandidateWire>>();
    qDBusRegisterMetaType<MemberWire>();
    qDBusRegisterMetaType<QList<MemberWire>>();
    qDBusRegisterMetaType<BatchWire>();
    qDBusRegisterMetaType<QList<BatchWire>>();
    qDBusRegisterMetaType<MissingWire>();
    qDBusRegisterMetaType<QList<MissingWire>>();
    return true;
  }();
  (void)registered;
}

CandidateWire toWire(const CandidateSummary& candidate) {
  const Candidate& row = candidate.candidate;
  return {
      .pkgbase = qs(row.pkgbase),
      .pkgnames = toStringList(row.pkgnames),
      .installed_version = qs(row.installed_version),
      .aur_version = qs(row.aur_version),
      .disabled = row.disabled,
      .reason = qs(holonight_packages_domain::buildReasonName(row.reason)),
      .reason_text = qs(candidate.reason_text),
  };
}

MemberWire toWire(const MemberSummary& member) {
  return {
      .pkgbase = qs(member.pkgbase),
      .pkgnames = toStringList(member.pkgnames),
      .build = qs(member.build),
      .state = qs(holonight_packages_domain::memberStateName(member.state)),
      .reason = qs(holonight_packages_domain::buildReasonName(member.reason)),
      .reason_text = qs(member.reason_text),
      .installed_version = qs(member.installed_version),
      .new_version = qs(member.new_version),
  };
}

BatchWire toWire(const BatchSummary& batch) {
  BatchWire wire{
      .id = qs(batch.id),
      .state = qs(holonight_packages_domain::batchStateName(batch.state)),
      .reason = qs(holonight_packages_domain::buildReasonName(batch.reason)),
      .reason_text = qs(batch.reason_text),
      .current = qs(batch.current),
      .created_at = batch.created_at,
      .ended_at = batch.ended_at,
      .members = {},
      .build_only = toStringList(batch.build_only),
  };
  wire.members.reserve(static_cast<qsizetype>(batch.members.size()));
  for (const MemberSummary& member : batch.members) {
    wire.members.push_back(toWire(member));
  }
  return wire;
}

MissingWire toWire(const MissingDependency& missing) {
  return {.name = qs(missing.name), .members = toStringList(missing.members)};
}

CandidateSummary fromWire(const CandidateWire& wire) {
  return {
      .candidate =
          Candidate{
              .pkgbase = ss(wire.pkgbase),
              .pkgnames = fromStringList(wire.pkgnames),
              .installed_version = ss(wire.installed_version),
              .aur_version = ss(wire.aur_version),
              .disabled = wire.disabled,
              .reason = reasonOf(wire.reason),
          },
      .reason_text = ss(wire.reason_text),
  };
}

std::optional<MemberSummary> fromWire(const MemberWire& wire) {
  const auto state = holonight_packages_domain::parseMemberState(ss(wire.state));
  if (!state) {
    return std::nullopt;
  }
  return MemberSummary{
      .pkgbase = ss(wire.pkgbase),
      .pkgnames = fromStringList(wire.pkgnames),
      .build = ss(wire.build),
      .state = *state,
      .reason = reasonOf(wire.reason),
      .reason_text = ss(wire.reason_text),
      .installed_version = ss(wire.installed_version),
      .new_version = ss(wire.new_version),
  };
}

std::optional<BatchSummary> fromWire(const BatchWire& wire) {
  const auto state = holonight_packages_domain::parseBatchState(ss(wire.state));
  if (!state) {
    return std::nullopt;
  }
  BatchSummary batch{
      .id = ss(wire.id),
      .state = *state,
      .reason = reasonOf(wire.reason),
      .reason_text = ss(wire.reason_text),
      .current = ss(wire.current),
      .created_at = wire.created_at,
      .ended_at = wire.ended_at,
      .members = {},
      .build_only = fromStringList(wire.build_only),
  };
  batch.members.reserve(static_cast<std::size_t>(wire.members.size()));
  for (const MemberWire& member : wire.members) {
    auto decoded = fromWire(member);
    if (!decoded) {
      return std::nullopt;
    }
    batch.members.push_back(std::move(*decoded));
  }
  return batch;
}

MissingDependency fromWire(const MissingWire& wire) {
  return {.name = ss(wire.name), .members = fromStringList(wire.members)};
}

QVariantList candidatesArguments(const std::vector<CandidateSummary>& rows) {
  registerAll();
  QList<CandidateWire> list;
  list.reserve(static_cast<qsizetype>(rows.size()));
  for (const CandidateSummary& row : rows) {
    list.push_back(toWire(row));
  }
  return {QVariant::fromValue(list)};
}

QVariantList beginArguments(const BeginData& reply) {
  registerAll();
  return {
      QVariant::fromValue(builds_wire::toWire(reply.result)),
      qs(reply.batch),
      toStringList(reply.toolchain_missing),
  };
}

QVariantList continueArguments(const ContinueData& reply) {
  registerAll();
  QList<MissingWire> list;
  list.reserve(static_cast<qsizetype>(reply.missing.size()));
  for (const MissingDependency& missing : reply.missing) {
    list.push_back(toWire(missing));
  }
  return {QVariant::fromValue(builds_wire::toWire(reply.result)), QVariant::fromValue(list)};
}

QVariantList getArguments(const GetData& reply) {
  registerAll();
  return {QVariant::fromValue(builds_wire::toWire(reply.result)), QVariant::fromValue(toWire(reply.batch))};
}

QVariantList listArguments(const std::vector<BatchSummary>& batches) {
  registerAll();
  QList<BatchWire> list;
  list.reserve(static_cast<qsizetype>(batches.size()));
  for (const BatchSummary& batch : batches) {
    list.push_back(toWire(batch));
  }
  return {QVariant::fromValue(list)};
}

QVariantList batchChangedArguments(const BatchSummary& batch) {
  registerAll();
  return {QVariant::fromValue(toWire(batch))};
}

std::expected<std::vector<CandidateSummary>, WireError> candidatesFromArguments(const QVariantList& arguments) {
  registerAll();
  if (arguments.size() != 1) {
    return malformed("ListCandidates argument count");
  }
  const auto rows = complexArgument<QList<CandidateWire>>(arguments[0]);
  if (!rows) {
    return malformed("ListCandidates signature");
  }
  std::vector<CandidateSummary> decoded;
  decoded.reserve(static_cast<std::size_t>(rows->size()));
  for (const CandidateWire& row : *rows) {
    decoded.push_back(fromWire(row));
  }
  return decoded;
}

std::expected<BeginData, WireError> beginFromArguments(const QVariantList& arguments) {
  registerAll();
  if (arguments.size() != 3) {
    return malformed("Begin argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto batch = basicArgument<QString>(arguments[1]);
  const auto missing = basicArgument<QStringList>(arguments[2]);
  if (!result || !batch || !missing) {
    return malformed("Begin signature");
  }
  return BeginData{.result = *result, .batch = ss(*batch), .toolchain_missing = fromStringList(*missing)};
}

std::expected<ContinueData, WireError> continueFromArguments(const QVariantList& arguments) {
  registerAll();
  if (arguments.size() != 2) {
    return malformed("Continue argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto missing = complexArgument<QList<MissingWire>>(arguments[1]);
  if (!result || !missing) {
    return malformed("Continue signature");
  }
  ContinueData data{.result = *result, .missing = {}};
  data.missing.reserve(static_cast<std::size_t>(missing->size()));
  for (const MissingWire& wire : *missing) {
    data.missing.push_back(fromWire(wire));
  }
  return data;
}

std::expected<GetData, WireError> getFromArguments(const QVariantList& arguments) {
  registerAll();
  if (arguments.size() != 2) {
    return malformed("Get argument count");
  }
  const auto result = resultArgument(arguments[0]);
  const auto wire = complexArgument<BatchWire>(arguments[1]);
  if (!result || !wire) {
    return malformed("Get signature");
  }
  // A refused Get carries an empty batch tuple; its empty state is not a value to decode.
  if (!result->ok()) {
    return GetData{.result = *result, .batch = {}};
  }
  auto batch = fromWire(*wire);
  if (!batch) {
    return malformed("Get value");
  }
  return GetData{.result = *result, .batch = std::move(*batch)};
}

std::expected<std::vector<BatchSummary>, WireError> listFromArguments(const QVariantList& arguments) {
  registerAll();
  if (arguments.size() != 1) {
    return malformed("List argument count");
  }
  const auto list = complexArgument<QList<BatchWire>>(arguments[0]);
  if (!list) {
    return malformed("List signature");
  }
  auto decoded = batchesFromWire(*list);
  if (!decoded) {
    return malformed("List value");
  }
  return std::move(*decoded);
}

std::expected<BatchSummary, WireError> batchChangedFromArguments(const QVariantList& arguments) {
  registerAll();
  if (arguments.size() != 1) {
    return malformed("BatchChanged argument count");
  }
  const auto wire = complexArgument<BatchWire>(arguments[0]);
  if (!wire) {
    return malformed("BatchChanged signature");
  }
  auto batch = fromWire(*wire);
  if (!batch) {
    return malformed("BatchChanged value");
  }
  return std::move(*batch);
}

}  // namespace batches_wire
