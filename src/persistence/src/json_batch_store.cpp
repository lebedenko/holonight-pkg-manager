#include "holonight_packages_persistence/json_batch_store.h"

#include "holonight_packages_persistence/atomic_file.h"
#include "holonight_packages_persistence/state_locations.h"
#include "json_fields.h"

#include <algorithm>
#include <span>
#include <utility>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::BatchMember;
using holonight_packages_domain::BatchRecord;
using holonight_packages_domain::BatchState;
using json_fields::integer;
using json_fields::string;
using json_fields::strings;
using json_fields::text;
using json_fields::textArray;

constexpr int kSchemaVersion = 1;

QJsonObject memberToJson(const BatchMember& member) {
  QJsonObject object{
      {QStringLiteral("pkgbase"), text(member.pkgbase)},
      {QStringLiteral("pkgnames"), textArray(member.pkgnames)},
      {QStringLiteral("installed"), text(member.installed_version)},
      {QStringLiteral("new"), text(member.new_version)},
      {QStringLiteral("build"), text(member.build)},
      {QStringLiteral("state"), text(holonight_packages_domain::memberStateName(member.state))},
      {QStringLiteral("reason"), text(holonight_packages_domain::buildReasonName(member.reason))},
      {QStringLiteral("reasonArg"), text(member.reason_arg)},
  };
  if (!member.reason_text.empty()) {
    object.insert(QStringLiteral("reasonText"), text(member.reason_text));
  }
  return object;
}

std::optional<BatchMember> memberFromJson(const QJsonValue& value) {
  if (!value.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto pkgbase = string(object, "pkgbase");
  auto pkgnames = strings(object, "pkgnames");
  auto installed = string(object, "installed");
  auto fresh = string(object, "new");
  auto build = string(object, "build");
  const auto stateText = string(object, "state");
  const auto reasonText = string(object, "reason");
  auto reasonArg = string(object, "reasonArg");
  std::string diagnostic;
  if (object.contains(QStringLiteral("reasonText"))) {
    auto valueText = string(object, "reasonText");
    if (!valueText || valueText->size() > holonight_packages_domain::kBatchReasonTextBytes) {
      return std::nullopt;
    }
    diagnostic = std::move(*valueText);
  }
  if (!pkgbase || !pkgnames || !installed || !fresh || !build || !stateText || !reasonText || !reasonArg) {
    return std::nullopt;
  }
  const auto state = holonight_packages_domain::parseMemberState(*stateText);
  const auto reason = holonight_packages_domain::parseBuildReason(*reasonText);
  if (!state || !reason || !holonight_packages_domain::isValidBuildPackageName(*pkgbase) ||
      (!build->empty() && !holonight_packages_domain::isValidBuildRef(*build)) ||
      !std::ranges::all_of(*pkgnames, holonight_packages_domain::isValidBuildPackageName)) {
    return std::nullopt;
  }
  return BatchMember{
      .pkgbase = std::move(*pkgbase),
      .pkgnames = std::move(*pkgnames),
      .installed_version = std::move(*installed),
      .new_version = std::move(*fresh),
      .build = std::move(*build),
      .state = *state,
      .reason = *reason,
      .reason_arg = std::move(*reasonArg),
      .reason_text = std::move(diagnostic),
  };
}

QByteArray batchToJson(const BatchRecord& record) {
  QJsonArray members;
  for (const BatchMember& member : record.members) {
    members.append(memberToJson(member));
  }
  const QJsonObject object{
      {QStringLiteral("schemaVersion"), kSchemaVersion},
      {QStringLiteral("id"), text(record.id)},
      {QStringLiteral("state"), text(holonight_packages_domain::batchStateName(record.state))},
      {QStringLiteral("reason"), text(holonight_packages_domain::buildReasonName(record.reason))},
      {QStringLiteral("createdAt"), static_cast<double>(record.created_at)},
      {QStringLiteral("endedAt"), static_cast<double>(record.ended_at)},
      {QStringLiteral("lastActivityAt"), static_cast<double>(record.last_activity_at)},
      {QStringLiteral("current"), text(record.current)},
      {QStringLiteral("members"), members},
      {QStringLiteral("buildOnly"), textArray(record.build_only)},
      {QStringLiteral("toolchain"), textArray(record.toolchain_installed)},
      {QStringLiteral("cleanupDismissed"), record.cleanup_dismissed},
  };
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<BatchRecord> batchFromJson(const QJsonObject& object, std::size_t membersMax) {
  auto batchId = string(object, "id");
  const auto stateText = string(object, "state");
  const auto reasonText = string(object, "reason");
  const auto createdAt = integer(object.value(QLatin1String("createdAt")));
  const auto endedAt = integer(object.value(QLatin1String("endedAt")));
  const auto lastActivityAt = integer(object.value(QLatin1String("lastActivityAt")));
  auto current = string(object, "current");
  auto buildOnly = strings(object, "buildOnly");
  auto toolchain = strings(object, "toolchain");
  const QJsonValue members = object.value(QLatin1String("members"));
  const QJsonValue dismissed = object.value(QLatin1String("cleanupDismissed"));
  if (!batchId || !stateText || !reasonText || !createdAt || !endedAt || !lastActivityAt || !current || !buildOnly ||
      !toolchain || !members.isArray() || !dismissed.isBool() ||
      std::cmp_greater(members.toArray().size(), membersMax)) {
    return std::nullopt;
  }
  const auto state = holonight_packages_domain::parseBatchState(*stateText);
  const auto reason = holonight_packages_domain::parseBuildReason(*reasonText);
  if (!state || !reason || !holonight_packages_domain::isValidBuildRef(*batchId)) {
    return std::nullopt;
  }
  BatchRecord record{
      .id = std::move(*batchId),
      .state = *state,
      .reason = *reason,
      .created_at = *createdAt,
      .ended_at = *endedAt,
      .last_activity_at = *lastActivityAt,
      .members = {},
      .build_only = std::move(*buildOnly),
      .toolchain_installed = std::move(*toolchain),
      .current = std::move(*current),
      .cleanup_dismissed = dismissed.toBool(),
  };
  for (const auto& item : members.toArray()) {
    auto member = memberFromJson(item);
    if (!member) {
      return std::nullopt;
    }
    record.members.push_back(std::move(*member));
  }
  return record;
}

// An ended batch whose cleanup offer is still open (build-only packages that were neither removed nor dismissed).
bool cleanupOpen(const BatchRecord& record) { return !record.build_only.empty() && !record.cleanup_dismissed; }

}  // namespace

JsonBatchStore::JsonBatchStore(std::filesystem::path state_dir, BatchStoreLimits limits, Journal journal)
    : state_dir_(std::move(state_dir)), limits_(limits), journal_(std::move(journal)) {}

std::expected<void, std::string> JsonBatchStore::saveBatch(const BatchRecord& record) {
  if (!holonight_packages_domain::isValidBuildRef(record.id) || record.members.size() > limits_.members_max ||
      std::ranges::any_of(record.members, [](const BatchMember& member) {
        return member.reason_text.size() > holonight_packages_domain::kBatchReasonTextBytes;
      })) {
    return std::unexpected(std::string("invalid batch record"));
  }
  const QByteArray json = batchToJson(record);
  if (std::cmp_greater(json.size(), limits_.record_file_max)) {
    return std::unexpected(std::string("batch record exceeds size limit"));
  }
  const auto file = batchesDir() / (record.id + ".json");
  if (auto made = ensurePrivateDirectory(state_dir_, file.parent_path()); !made) {
    return made;
  }
  const std::string bytes = json.toStdString();
  return writeFileAtomically(file, ".batch-", std::span<const char>(bytes.data(), bytes.size()), before_rename_);
}

std::optional<BatchRecord> JsonBatchStore::read(const std::filesystem::path& file) const {
  const auto object = json_fields::readObject(file, limits_.record_file_max, kSchemaVersion);
  auto record = object ? batchFromJson(*object, limits_.members_max) : std::nullopt;
  if (!record || record->id != file.stem().string()) {
    if (journal_) {
      journal_("batch record skipped: " + file.filename().string() + " is invalid");
    }
    return std::nullopt;
  }
  return record;
}

std::optional<BatchRecord> JsonBatchStore::loadBatch(std::string_view batch) const {
  if (!holonight_packages_domain::isValidBuildRef(batch)) {
    return std::nullopt;
  }
  const auto file = batchesDir() / (std::string(batch) + ".json");
  std::error_code error;
  if (!std::filesystem::is_regular_file(file, error)) {
    return std::nullopt;
  }
  return read(file);
}

std::vector<BatchRecord> JsonBatchStore::loadBatches() const {
  std::vector<BatchRecord> records;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(batchesDir(), error)) {
    const std::string name = entry.path().filename().string();
    if (!entry.is_regular_file(error) || !name.ends_with(".json") ||
        !holonight_packages_domain::isValidBuildRef(entry.path().stem().string())) {
      continue;
    }
    if (auto record = read(entry.path())) {
      records.push_back(std::move(*record));
    }
  }
  std::ranges::sort(records, [](const BatchRecord& left, const BatchRecord& right) {
    return left.created_at != right.created_at ? left.created_at < right.created_at : left.id < right.id;
  });
  return records;
}

void JsonBatchStore::prune() {
  std::vector<BatchRecord> closed;
  for (BatchRecord& record : loadBatches()) {
    if (record.state == BatchState::Ended && !cleanupOpen(record)) {
      closed.push_back(std::move(record));
    }
  }
  // Newest end first; equal ends by id, so the order is total.
  std::ranges::sort(closed, [](const BatchRecord& left, const BatchRecord& right) {
    return left.ended_at != right.ended_at ? left.ended_at > right.ended_at : left.id > right.id;
  });
  for (std::size_t index = limits_.batches_kept; index < closed.size(); ++index) {
    std::error_code ignored;
    std::filesystem::remove(batchesDir() / (closed[index].id + ".json"), ignored);
  }
}

}  // namespace holonight_packages_persistence
