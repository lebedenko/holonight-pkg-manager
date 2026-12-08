#include "holonight_packages_persistence/json_build_store.h"

#include "holonight_packages_persistence/atomic_file.h"
#include "holonight_packages_persistence/state_locations.h"

#include <QByteArray>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <span>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::ApprovalRecord;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::DependencyEntry;

constexpr int kSchemaVersion = 1;

QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }

QJsonArray textArray(const std::vector<std::string>& values) {
  QJsonArray array;
  for (const std::string& value : values) {
    array.append(text(value));
  }
  return array;
}

// JSON numbers are doubles: accept only integral values that a double holds exactly.
std::optional<std::int64_t> integer(const QJsonValue& value) {
  static constexpr double kMaxExact = 9007199254740992.0;  // 2^53
  if (!value.isDouble()) {
    return std::nullopt;
  }
  const double number = value.toDouble();
  if (!std::isfinite(number) || std::trunc(number) != number || std::fabs(number) > kMaxExact) {
    return std::nullopt;
  }
  return static_cast<std::int64_t>(number);
}

std::optional<std::string> string(const QJsonObject& object, const char* key) {
  const QJsonValue value = object.value(QLatin1String(key));
  if (!value.isString()) {
    return std::nullopt;
  }
  return value.toString().toStdString();
}

std::optional<std::vector<std::string>> strings(const QJsonObject& object, const char* key) {
  const QJsonValue value = object.value(QLatin1String(key));
  if (!value.isArray()) {
    return std::nullopt;
  }
  std::vector<std::string> result;
  for (const auto& item : value.toArray()) {
    if (!item.isString()) {
      return std::nullopt;
    }
    result.push_back(item.toString().toStdString());
  }
  return result;
}

// Reads a whole file of at most `limit` bytes; nullopt when it is missing, larger or unreadable.
std::optional<QByteArray> readSmallFile(const std::filesystem::path& path, std::uint64_t limit) {
  QFile file(QString::fromStdString(path.string()));
  if (!file.open(QIODevice::ReadOnly) || std::cmp_greater(file.size(), limit)) {
    return std::nullopt;
  }
  QByteArray bytes = file.read(static_cast<qint64>(limit) + 1);
  if (std::cmp_greater(bytes.size(), limit)) {
    return std::nullopt;
  }
  return bytes;
}

std::optional<QJsonObject> readObject(const std::filesystem::path& path, std::uint64_t limit) {
  const auto bytes = readSmallFile(path, limit);
  if (!bytes) {
    return std::nullopt;
  }
  QJsonParseError error{};
  const QJsonDocument document = QJsonDocument::fromJson(*bytes, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    return std::nullopt;
  }
  QJsonObject object = document.object();
  if (integer(object.value(QLatin1String("schemaVersion"))) != kSchemaVersion) {
    return std::nullopt;
  }
  return object;
}

QJsonObject dependencyToJson(const DependencyEntry& entry) {
  return QJsonObject{
      {QStringLiteral("text"), text(entry.text)},
      {QStringLiteral("name"), text(entry.name)},
      {QStringLiteral("kind"), text(holonight_packages_domain::dependencyKindName(entry.kind))},
      {QStringLiteral("class"), text(holonight_packages_domain::dependencyClassName(entry.klass))},
      {QStringLiteral("repo"), text(entry.repository)},
      {QStringLiteral("target"), text(entry.target)},
  };
}

std::optional<DependencyEntry> dependencyFromJson(const QJsonValue& value) {
  if (!value.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto entryText = string(object, "text");
  auto name = string(object, "name");
  const auto kindText = string(object, "kind");
  const auto classText = string(object, "class");
  auto repository = string(object, "repo");
  auto target = string(object, "target");
  if (!entryText || !name || !kindText || !classText || !repository || !target) {
    return std::nullopt;
  }
  const auto kind = holonight_packages_domain::parseDependencyKind(*kindText);
  const auto klass = holonight_packages_domain::parseDependencyClass(*classText);
  if (!kind || !klass) {
    return std::nullopt;
  }
  return DependencyEntry{
      .text = std::move(*entryText),
      .name = std::move(*name),
      .kind = *kind,
      .klass = *klass,
      .repository = std::move(*repository),
      .target = std::move(*target),
  };
}

QByteArray buildToJson(const BuildRecord& record) {
  QJsonArray dependencies;
  for (const DependencyEntry& entry : record.dependencies) {
    dependencies.append(dependencyToJson(entry));
  }
  const QJsonObject object{
      {QStringLiteral("schemaVersion"), kSchemaVersion},
      {QStringLiteral("id"), text(record.id)},
      {QStringLiteral("pkgbase"), text(record.pkgbase)},
      {QStringLiteral("pkgname"), text(record.pkgname)},
      {QStringLiteral("kind"), text(holonight_packages_domain::buildKindName(record.kind))},
      {QStringLiteral("state"), text(holonight_packages_domain::buildStateName(record.state))},
      {QStringLiteral("reason"), text(holonight_packages_domain::buildReasonName(record.reason))},
      {QStringLiteral("commit"), text(record.commit)},
      {QStringLiteral("baseline"), text(record.baseline)},
      {QStringLiteral("approved"), record.approved},
      {QStringLiteral("startedAt"), static_cast<double>(record.started_at)},
      {QStringLiteral("endedAt"), static_cast<double>(record.ended_at)},
      {QStringLiteral("lastActivityAt"), static_cast<double>(record.last_activity_at)},
      {QStringLiteral("unit"), text(record.unit)},
      {QStringLiteral("logLines"), static_cast<double>(record.log_lines)},
      {QStringLiteral("dependencies"), dependencies},
      {QStringLiteral("buildOnly"), textArray(record.build_only)},
      {QStringLiteral("outputs"), textArray(record.outputs)},
  };
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

bool validCommitOrEmpty(std::string_view commit) {
  return commit.empty() || holonight_packages_domain::isValidCommitId(commit);
}

// The scalar members; nullopt on a missing key or a wrong type.
std::optional<BuildRecord> buildScalarsFromJson(const QJsonObject& object) {
  auto buildId = string(object, "id");
  auto pkgbase = string(object, "pkgbase");
  auto pkgname = string(object, "pkgname");
  const auto kindText = string(object, "kind");
  const auto stateText = string(object, "state");
  const auto reasonText = string(object, "reason");
  auto commit = string(object, "commit");
  auto baseline = string(object, "baseline");
  auto unit = string(object, "unit");
  const QJsonValue approved = object.value(QLatin1String("approved"));
  const auto startedAt = integer(object.value(QLatin1String("startedAt")));
  const auto endedAt = integer(object.value(QLatin1String("endedAt")));
  const auto lastActivityAt = integer(object.value(QLatin1String("lastActivityAt")));
  const auto logLines = integer(object.value(QLatin1String("logLines")));
  if (!buildId || !pkgbase || !pkgname || !kindText || !stateText || !reasonText || !commit || !baseline || !unit ||
      !approved.isBool() || !startedAt || !endedAt || !lastActivityAt || !logLines) {
    return std::nullopt;
  }
  const auto kind = holonight_packages_domain::parseBuildKind(*kindText);
  const auto state = holonight_packages_domain::parseBuildState(*stateText);
  const auto reason = holonight_packages_domain::parseBuildReason(*reasonText);
  if (!kind || !state || !reason || !std::in_range<std::uint32_t>(*logLines)) {
    return std::nullopt;
  }
  return BuildRecord{
      .id = std::move(*buildId),
      .pkgbase = std::move(*pkgbase),
      .pkgname = std::move(*pkgname),
      .kind = *kind,
      .state = *state,
      .reason = *reason,
      .commit = std::move(*commit),
      .baseline = std::move(*baseline),
      .approved = approved.toBool(),
      .started_at = *startedAt,
      .ended_at = *endedAt,
      .last_activity_at = *lastActivityAt,
      .unit = std::move(*unit),
      .log_lines = static_cast<std::uint32_t>(*logLines),
      .dependencies = {},
      .build_only = {},
      .outputs = {},
  };
}

std::optional<BuildRecord> buildFromJson(const QJsonObject& object) {
  auto record = buildScalarsFromJson(object);
  if (!record || !holonight_packages_domain::isValidBuildRef(record->id) ||
      !holonight_packages_domain::isValidBuildPackageName(record->pkgbase) || !validCommitOrEmpty(record->commit) ||
      !validCommitOrEmpty(record->baseline)) {
    return std::nullopt;
  }
  const QJsonValue dependencies = object.value(QLatin1String("dependencies"));
  auto buildOnly = strings(object, "buildOnly");
  auto outputs = strings(object, "outputs");
  if (!dependencies.isArray() || !buildOnly || !outputs) {
    return std::nullopt;
  }
  for (const auto& item : dependencies.toArray()) {
    auto entry = dependencyFromJson(item);
    if (!entry) {
      return std::nullopt;
    }
    record->dependencies.push_back(std::move(*entry));
  }
  record->build_only = std::move(*buildOnly);
  record->outputs = std::move(*outputs);
  return record;
}

QByteArray approvalToJson(const ApprovalRecord& approval) {
  const QJsonObject object{
      {QStringLiteral("schemaVersion"), kSchemaVersion},
      {QStringLiteral("pkgbase"), text(approval.pkgbase)},
      {QStringLiteral("commit"), text(approval.commit)},
      {QStringLiteral("approvedAt"), static_cast<double>(approval.approved_at)},
      {QStringLiteral("build"), text(approval.build)},
      {QStringLiteral("review"), text(holonight_packages_domain::reviewKindName(approval.review))},
  };
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<ApprovalRecord> approvalFromJson(const QJsonObject& object) {
  auto pkgbase = string(object, "pkgbase");
  auto commit = string(object, "commit");
  auto build = string(object, "build");
  const auto reviewText = string(object, "review");
  const auto approvedAt = integer(object.value(QLatin1String("approvedAt")));
  if (!pkgbase || !commit || !build || !reviewText || !approvedAt) {
    return std::nullopt;
  }
  const auto review = holonight_packages_domain::parseReviewKind(*reviewText);
  if (!review || !holonight_packages_domain::isValidBuildPackageName(*pkgbase) ||
      !holonight_packages_domain::isValidCommitId(*commit) || !holonight_packages_domain::isValidBuildRef(*build)) {
    return std::nullopt;
  }
  return ApprovalRecord{
      .pkgbase = std::move(*pkgbase),
      .commit = std::move(*commit),
      .approved_at = *approvedAt,
      .build = std::move(*build),
      .review = *review,
  };
}

// Regular files of `directory` whose name ends with `suffix` and whose stem passes `valid`.
std::vector<std::filesystem::path> filesWithSuffix(const std::filesystem::path& directory, std::string_view suffix,
                                                   bool (*valid)(std::string_view) noexcept) {
  std::vector<std::filesystem::path> files;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
    const std::string name = entry.path().filename().string();
    if (!entry.is_regular_file(error) || !name.ends_with(suffix)) {
      continue;
    }
    if (valid(std::string_view(name).substr(0, name.size() - suffix.size()))) {
      files.push_back(entry.path());
    }
  }
  std::ranges::sort(files);
  return files;
}

bool keptRegardless(BuildState state) {
  return !holonight_packages_domain::isFinalBuildState(state);  // active, ready and installing builds
}

// Newest end first; equal ends by id, so the order is total.
bool newerEnd(const BuildRecord& left, const BuildRecord& right) {
  return left.ended_at != right.ended_at ? left.ended_at > right.ended_at : left.id > right.id;
}

}  // namespace

JsonBuildStore::JsonBuildStore(std::filesystem::path state_dir, BuildStoreLimits limits)
    : state_dir_(std::move(state_dir)), limits_(limits) {}

std::expected<void, std::string> JsonBuildStore::write(const std::filesystem::path& file, std::string_view prefix,
                                                       const std::string& bytes) {
  if (auto made = ensurePrivateDirectory(state_dir_, file.parent_path()); !made) {
    return made;
  }
  return writeFileAtomically(file, prefix, std::span<const char>(bytes.data(), bytes.size()), before_rename_);
}

std::expected<void, std::string> JsonBuildStore::saveBuild(const BuildRecord& record) {
  if (!holonight_packages_domain::isValidBuildRef(record.id) ||
      !holonight_packages_domain::isValidBuildPackageName(record.pkgbase) || !validCommitOrEmpty(record.commit) ||
      !validCommitOrEmpty(record.baseline)) {
    return std::unexpected(std::string("invalid build record"));
  }
  const QByteArray json = buildToJson(record);
  if (std::cmp_greater(json.size(), limits_.record_file_max)) {
    return std::unexpected(std::string("build record exceeds size limit"));
  }
  return write(buildsDir() / (record.id + ".json"), ".build-", json.toStdString());
}

std::optional<BuildRecord> JsonBuildStore::loadBuild(std::string_view build) const {
  if (!holonight_packages_domain::isValidBuildRef(build)) {
    return std::nullopt;
  }
  const auto object = readObject(buildsDir() / (std::string(build) + ".json"), limits_.record_file_max);
  if (!object) {
    return std::nullopt;
  }
  auto record = buildFromJson(*object);
  if (!record || record->id != build) {
    return std::nullopt;
  }
  return record;
}

std::vector<BuildRecord> JsonBuildStore::loadBuilds() const {
  std::vector<BuildRecord> records;
  for (const auto& file : filesWithSuffix(buildsDir(), ".json", &holonight_packages_domain::isValidBuildRef)) {
    if (auto record = loadBuild(file.stem().string())) {
      records.push_back(std::move(*record));
    }
  }
  std::ranges::sort(records, [](const BuildRecord& left, const BuildRecord& right) {
    return left.started_at != right.started_at ? left.started_at < right.started_at : left.id < right.id;
  });
  return records;
}

std::vector<ApprovalRecord> JsonBuildStore::approvalsOf(std::string_view pkgbase) const {
  std::vector<ApprovalRecord> approvals;
  if (!holonight_packages_domain::isValidBuildPackageName(pkgbase)) {
    return approvals;
  }
  const auto directory = approvalsDir() / std::string(pkgbase);
  for (const auto& file : filesWithSuffix(directory, ".json", &holonight_packages_domain::isValidCommitId)) {
    const auto object = readObject(file, limits_.record_file_max);
    if (!object) {
      continue;
    }
    auto approval = approvalFromJson(*object);
    if (approval && approval->pkgbase == pkgbase && approval->commit == file.stem().string()) {
      approvals.push_back(std::move(*approval));
    }
  }
  // Newest first; equal times by commit, so the order is total.
  std::ranges::sort(approvals, [](const ApprovalRecord& left, const ApprovalRecord& right) {
    return left.approved_at != right.approved_at ? left.approved_at > right.approved_at : left.commit > right.commit;
  });
  return approvals;
}

std::expected<void, std::string> JsonBuildStore::saveApproval(const ApprovalRecord& approval) {
  if (!holonight_packages_domain::isValidBuildPackageName(approval.pkgbase) ||
      !holonight_packages_domain::isValidCommitId(approval.commit) ||
      !holonight_packages_domain::isValidBuildRef(approval.build)) {
    return std::unexpected(std::string("invalid approval record"));
  }
  const auto directory = approvalsDir() / approval.pkgbase;
  const QByteArray json = approvalToJson(approval);
  if (auto written = write(directory / (approval.commit + ".json"), ".approval-", json.toStdString()); !written) {
    return written;
  }
  const auto approvals = approvalsOf(approval.pkgbase);
  for (std::size_t index = limits_.approvals_per_pkgbase; index < approvals.size(); ++index) {
    if (approvals[index].commit == approval.commit) {
      continue;  // the approval just written always stays
    }
    std::error_code ignored;
    std::filesystem::remove(directory / (approvals[index].commit + ".json"), ignored);
  }
  return {};
}

std::optional<ApprovalRecord> JsonBuildStore::latestApproval(std::string_view pkgbase) const {
  auto approvals = approvalsOf(pkgbase);
  if (approvals.empty()) {
    return std::nullopt;
  }
  return std::move(approvals.front());
}

std::filesystem::path JsonBuildStore::logPath(std::string_view build) const {
  return logsDir() / (std::string(build) + ".log");
}

std::expected<std::filesystem::path, std::string> JsonBuildStore::createLog(std::string_view build) {
  if (!holonight_packages_domain::isValidBuildRef(build)) {
    return std::unexpected(std::string("invalid build id"));
  }
  if (auto made = ensurePrivateDirectory(state_dir_, logsDir()); !made) {
    return std::unexpected(made.error());
  }
  auto path = logPath(build);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): open(2) is variadic.
  const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (descriptor < 0) {
    return std::unexpected("cannot create " + path.string() + ": " + std::strerror(errno));
  }
  const bool restricted = ::fchmod(descriptor, 0600) == 0;
  ::close(descriptor);
  if (!restricted) {
    return std::unexpected("cannot restrict " + path.string());
  }
  return path;
}

void JsonBuildStore::pruneRecords(const std::vector<BuildRecord>& records) const {
  std::vector<BuildRecord> ended;
  for (const BuildRecord& record : records) {
    if (!keptRegardless(record.state)) {
      ended.push_back(record);
    }
  }
  std::ranges::sort(ended, newerEnd);
  for (std::size_t index = limits_.records_kept; index < ended.size(); ++index) {
    std::error_code ignored;
    std::filesystem::remove(buildsDir() / (ended[index].id + ".json"), ignored);
  }
}

void JsonBuildStore::pruneLogs(const std::vector<BuildRecord>& records) const {
  std::map<std::string, const BuildRecord*, std::less<>> byId;
  for (const BuildRecord& record : records) {
    byId.emplace(record.id, &record);
  }
  struct Log {
    std::filesystem::path path;
    std::int64_t ended_at = 0;  // 0 for a log without a record: the oldest
    std::string id;
    std::uint64_t size = 0;
  };
  std::vector<Log> candidates;
  std::uint64_t total = 0;
  for (const auto& file : filesWithSuffix(logsDir(), ".log", &holonight_packages_domain::isValidBuildRef)) {
    std::error_code error;
    const std::uint64_t size = std::filesystem::file_size(file, error);
    total += error ? 0 : size;
    const std::string buildId = file.stem().string();
    const auto found = byId.find(buildId);
    if (found != byId.end() && holonight_packages_domain::isActiveBuildState(found->second->state)) {
      continue;  // never the log of a running build
    }
    candidates.push_back(Log{
        .path = file,
        .ended_at = found != byId.end() ? found->second->ended_at : 0,
        .id = buildId,
        .size = error ? 0 : size,
    });
  }
  std::ranges::sort(candidates, [](const Log& left, const Log& right) {
    return left.ended_at != right.ended_at ? left.ended_at > right.ended_at : left.id > right.id;
  });
  // Oldest first: beyond the kept count, then while the total is over the limit.
  for (std::size_t index = candidates.size(); index > 0; --index) {
    const Log& log = candidates[index - 1];
    if (index <= limits_.logs_kept && total <= limits_.logs_total_max) {
      break;
    }
    std::error_code error;
    if (std::filesystem::remove(log.path, error)) {
      total -= log.size;
    }
  }
}

void JsonBuildStore::prune() {
  const auto records = loadBuilds();
  pruneLogs(records);
  pruneRecords(records);
}

}  // namespace holonight_packages_persistence
