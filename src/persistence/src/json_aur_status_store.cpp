#include "holonight_packages_persistence/json_aur_status_store.h"

#include "holonight_packages_persistence/atomic_file.h"

#include <QByteArray>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurFileState;
using holonight_packages_domain::AurLinkTemplate;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::AurStatusLoad;
using holonight_packages_domain::AurStoreError;
using holonight_packages_domain::kMaxErrorBytes;
using holonight_packages_domain::kMaxMaintainerBytes;
using holonight_packages_domain::kMaxStatusEntries;
using holonight_packages_domain::truncateUtf8;

struct ClassificationName {
  AurClassification value;
  std::string_view text;
};

constexpr auto kClassificationNames = std::to_array<ClassificationName>({
    {.value = AurClassification::AurUpdate, .text = "aurUpdate"},
    {.value = AurClassification::UpToDate, .text = "upToDate"},
    {.value = AurClassification::InstalledNewer, .text = "installedNewer"},
    {.value = AurClassification::Development, .text = "development"},
    {.value = AurClassification::NotFound, .text = "notFound"},
});

QString toText(AurClassification classification) {
  const auto* found = std::ranges::find(kClassificationNames, classification, &ClassificationName::value);
  return QString::fromUtf8(found->text.data(), static_cast<qsizetype>(found->text.size()));
}

std::optional<AurClassification> parseClassification(const QJsonValue& value) {
  if (!value.isString()) {
    return std::nullopt;
  }
  const std::string text = value.toString().toStdString();
  const auto* found = std::ranges::find(kClassificationNames, std::string_view(text), &ClassificationName::text);
  if (found == kClassificationNames.end()) {
    return std::nullopt;
  }
  return found->value;
}

// JSON numbers are doubles: accept only integral values that a double holds exactly.
std::optional<std::int64_t> parseInteger(const QJsonValue& value) {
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

std::optional<std::string> parseString(const QJsonValue& value, bool required_non_empty) {
  if (!value.isString()) {
    return std::nullopt;
  }
  std::string text = value.toString().toStdString();
  if (required_non_empty && text.empty()) {
    return std::nullopt;
  }
  return text;
}

// Optional keys: absent is fine, present must be well-formed.
bool readOptionalString(const QJsonObject& object, const char* key, std::size_t max_bytes, std::string& target) {
  if (!object.contains(key)) {
    return true;
  }
  auto text = parseString(object.value(key), true);
  if (!text || text->size() > max_bytes) {
    return false;
  }
  target = std::move(*text);
  return true;
}

std::optional<AurEntry> parseEntry(const QJsonValue& value) {
  if (!value.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto name = parseString(object.value("name"), true);
  auto installed_version = parseString(object.value("installedVersion"), true);
  const auto last_lookup_at = parseInteger(object.value("lastLookupAt"));
  if (!name || !installed_version || !last_lookup_at) {
    return std::nullopt;
  }
  AurEntry entry{.name = std::move(*name), .installed_version = std::move(*installed_version)};
  entry.last_lookup_at = *last_lookup_at;
  if (object.contains("classification")) {
    entry.classification = parseClassification(object.value("classification"));
    if (!entry.classification) {
      return std::nullopt;
    }
  }
  if (object.contains("maintainer")) {
    std::string maintainer;
    if (!readOptionalString(object, "maintainer", kMaxMaintainerBytes, maintainer)) {
      return std::nullopt;
    }
    entry.maintainer = std::move(maintainer);
  }
  if (object.contains("outOfDate")) {
    entry.out_of_date = parseInteger(object.value("outOfDate"));
    if (!entry.out_of_date) {
      return std::nullopt;
    }
  }
  static constexpr auto kUnbounded = static_cast<std::size_t>(JsonAurStatusStore::kMaxFileBytes);
  if (!readOptionalString(object, "aurVersion", kUnbounded, entry.aur_version) ||
      !readOptionalString(object, "base", kUnbounded, entry.package_base) ||
      !readOptionalString(object, "lastError", kMaxErrorBytes, entry.last_error)) {
    return std::nullopt;
  }
  return entry;
}

std::optional<AurLinkTemplate> parseLinkTemplate(const QJsonValue& value) {
  if (!value.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto label = parseString(object.value("label"), true);
  auto url = parseString(object.value("url"), true);
  if (!label || !url) {
    return std::nullopt;
  }
  return AurLinkTemplate{.label = std::move(*label), .url = std::move(*url)};
}

std::optional<AurStatus> parse(const QByteArray& bytes) {
  if (std::cmp_greater(bytes.size(), JsonAurStatusStore::kMaxFileBytes)) {
    return std::nullopt;
  }
  QJsonParseError error{};
  const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    return std::nullopt;
  }
  const QJsonObject root = document.object();
  if (parseInteger(root.value("schemaVersion")) != JsonAurStatusStore::kSchemaVersion) {
    return std::nullopt;
  }
  const QJsonValue templates = root.value("linkTemplates");
  const QJsonValue packages = root.value("packages");
  if (!templates.isArray() || !packages.isArray() ||
      std::cmp_greater(templates.toArray().size(), JsonAurStatusStore::kMaxLinkTemplates) ||
      std::cmp_greater(packages.toArray().size(), kMaxStatusEntries)) {
    return std::nullopt;
  }
  AurStatus status;
  for (const auto& value : templates.toArray()) {
    auto link = parseLinkTemplate(value);
    if (!link) {
      return std::nullopt;
    }
    status.link_templates.push_back(std::move(*link));
  }
  std::set<std::string, std::less<>> names;
  const QJsonArray rows = packages.toArray();
  status.entries.reserve(static_cast<std::size_t>(rows.size()));
  for (const auto& value : rows) {
    auto entry = parseEntry(value);
    if (!entry || !names.insert(entry->name).second) {
      return std::nullopt;
    }
    status.entries.push_back(std::move(*entry));
  }
  std::ranges::sort(status.entries, {}, &AurEntry::name);
  return status;
}

QString toQString(const std::string& text) { return QString::fromStdString(text); }

QByteArray serialize(const AurStatus& status) {
  QJsonObject root;
  root["schemaVersion"] = JsonAurStatusStore::kSchemaVersion;
  QJsonArray templates;
  for (const AurLinkTemplate& link : status.link_templates) {
    templates.append(QJsonObject{{"label", toQString(link.label)}, {"url", toQString(link.url)}});
  }
  root["linkTemplates"] = templates;

  std::vector<const AurEntry*> sorted;
  sorted.reserve(status.entries.size());
  for (const AurEntry& entry : status.entries) {
    sorted.push_back(&entry);
  }
  std::ranges::sort(sorted, {}, [](const AurEntry* entry) -> const std::string& { return entry->name; });

  QJsonArray packages;
  for (const AurEntry* entry : sorted) {
    QJsonObject row;
    row["name"] = toQString(entry->name);
    row["installedVersion"] = toQString(entry->installed_version);
    row["lastLookupAt"] = static_cast<double>(entry->last_lookup_at);
    if (entry->classification) {
      row["classification"] = toText(*entry->classification);
    }
    if (!entry->aur_version.empty()) {
      row["aurVersion"] = toQString(entry->aur_version);
    }
    if (!entry->package_base.empty()) {
      row["base"] = toQString(entry->package_base);
    }
    if (entry->maintainer && !entry->maintainer->empty()) {
      row["maintainer"] = toQString(truncateUtf8(*entry->maintainer, kMaxMaintainerBytes));
    }
    if (entry->out_of_date) {
      row["outOfDate"] = static_cast<double>(*entry->out_of_date);
    }
    if (!entry->last_error.empty()) {  // stale if and only if present (DESIGN 4.2)
      row["lastError"] = toQString(truncateUtf8(entry->last_error, kMaxErrorBytes));
    }
    packages.append(row);
  }
  root["packages"] = packages;
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

AurStatusLoad invalid() { return {.status = std::nullopt, .state = AurFileState::Invalid}; }
AurStatusLoad absent() { return {.status = std::nullopt, .state = AurFileState::Absent}; }

}  // namespace

JsonAurStatusStore::JsonAurStatusStore(std::filesystem::path file, JsonAurStatusStoreHooks hooks)
    : file_(std::move(file)), hooks_(std::move(hooks)) {}

std::expected<AurStatusLoad, AurStoreError> JsonAurStatusStore::load() const {
  if (file_.empty()) {
    return absent();
  }
  std::error_code fs_error;
  const auto status = std::filesystem::symlink_status(file_, fs_error);
  if (fs_error == std::errc::no_such_file_or_directory || fs_error == std::errc::not_a_directory ||
      (!fs_error && !std::filesystem::exists(status))) {
    return absent();
  }
  if (fs_error) {
    return std::unexpected(AurStoreError{"cannot stat " + file_.string() + ": " + fs_error.message()});
  }
  if (!std::filesystem::is_regular_file(status)) {
    return invalid();
  }
  QFile input(QString::fromStdString(file_.string()));
  if (!input.open(QIODevice::ReadOnly)) {
    if (!input.exists()) {
      return absent();
    }
    return std::unexpected(AurStoreError{"cannot read " + file_.string() + ": " + input.errorString().toStdString()});
  }
  const QByteArray bytes = input.read(static_cast<qint64>(kMaxFileBytes) + 1);
  auto parsed = parse(bytes);
  if (!parsed) {
    return invalid();
  }
  return AurStatusLoad{.status = std::move(parsed), .state = AurFileState::Valid};
}

std::expected<void, AurStoreError> JsonAurStatusStore::save(const AurStatus& status) {
  const QByteArray bytes = serialize(status);
  if (!parse(bytes)) {
    return std::unexpected(AurStoreError{"serialized AUR status exceeds limits or violates the schema"});
  }
  bool disabled = false;
  auto written = writeFileAtomically(file_, ".aur-status-",
                                     std::span<const char>(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                                     [this, &disabled] {
                                       if (hooks_.before_rename && !hooks_.before_rename()) {
                                         return false;
                                       }
                                       disabled = hooks_.enabled && !hooks_.enabled();
                                       return !disabled;
                                     });
  if (!written) {
    return std::unexpected(AurStoreError{disabled ? "AUR is disabled" : std::move(written.error())});
  }
  return {};
}

}  // namespace holonight_packages_persistence
