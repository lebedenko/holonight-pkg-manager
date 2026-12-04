#include "holonight_packages_persistence/json_news_cache_store.h"

#include "holonight_packages_persistence/atomic_file.h"

#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QTimeZone>

#include <optional>
#include <span>
#include <system_error>
#include <utility>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::NewsCache;
using holonight_packages_domain::NewsCacheLoad;
using holonight_packages_domain::NewsFileState;
using holonight_packages_domain::NewsItem;
using holonight_packages_domain::NewsStoreError;
using holonight_packages_domain::NewsTime;

QString formatTime(NewsTime time) {
  return QDateTime::fromSecsSinceEpoch(time.time_since_epoch().count(), QTimeZone::UTC).toString(Qt::ISODate);
}

// Strict: exactly "YYYY-MM-DDTHH:MM:SSZ" (whole seconds, UTC).
std::optional<NewsTime> parseTime(const QJsonValue& value) {
  if (!value.isString()) {
    return std::nullopt;
  }
  const QString text = value.toString();
  static constexpr std::string_view kShape = "dddd-dd-ddTdd:dd:ddZ";
  if (std::cmp_not_equal(text.size(), kShape.size())) {
    return std::nullopt;
  }
  for (std::size_t index = 0; index < kShape.size(); ++index) {
    const QChar character = text.at(static_cast<qsizetype>(index));
    if (kShape[index] == 'd' ? !character.isDigit() || character.unicode() > 0x7F
                             : character != QLatin1Char(kShape[index])) {
      return std::nullopt;
    }
  }
  const QDateTime parsed = QDateTime::fromString(text, Qt::ISODate);
  if (!parsed.isValid() || parsed.offsetFromUtc() != 0) {
    return std::nullopt;
  }
  return NewsTime{std::chrono::seconds{parsed.toSecsSinceEpoch()}};
}

std::optional<std::string> boundedString(const QJsonValue& value, std::size_t max_bytes, bool required_non_empty) {
  if (!value.isString()) {
    return std::nullopt;
  }
  std::string text = value.toString().toStdString();
  if (text.size() > max_bytes || (required_non_empty && text.empty())) {
    return std::nullopt;
  }
  return text;
}

std::optional<NewsItem> parseItem(const QJsonValue& value) {
  if (!value.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto guid = boundedString(object.value("guid"), JsonNewsCacheStore::kMaxGuidBytes, true);
  auto title = boundedString(object.value("title"), JsonNewsCacheStore::kMaxTitleBytes, true);
  auto link = boundedString(object.value("link"), JsonNewsCacheStore::kMaxLinkBytes, true);
  const auto published = parseTime(object.value("pubDate"));
  if (!guid || !title || !link || !published) {
    return std::nullopt;
  }
  return NewsItem{
      .guid = std::move(*guid),
      .title = std::move(*title),
      .link = std::move(*link),
      .published = *published,
  };
}

// Optional metadata: absent is fine, present must be well-formed.
bool readOptionalTime(const QJsonObject& root, const char* key, std::optional<NewsTime>& target) {
  if (!root.contains(key)) {
    return true;
  }
  target = parseTime(root.value(key));
  return target.has_value();
}

bool readOptionalString(const QJsonObject& root, const char* key, std::string& target) {
  if (!root.contains(key)) {
    return true;
  }
  auto text = boundedString(root.value(key), JsonNewsCacheStore::kMaxLinkBytes, false);
  if (!text) {
    return false;
  }
  target = std::move(*text);
  return true;
}

std::optional<NewsCache> parse(const QByteArray& bytes) {
  if (std::cmp_greater(bytes.size(), JsonNewsCacheStore::kMaxFileBytes)) {
    return std::nullopt;
  }
  QJsonParseError error{};
  const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    return std::nullopt;
  }
  const QJsonObject root = document.object();
  if (root.value("schemaVersion").toInt(-1) != JsonNewsCacheStore::kSchemaVersion ||
      !root.value("schemaVersion").isDouble()) {
    return std::nullopt;
  }
  NewsCache cache;
  if (root.contains("enabled")) {
    if (!root.value("enabled").isBool()) {
      return std::nullopt;
    }
    cache.enabled = root.value("enabled").toBool();
  }
  if (!readOptionalTime(root, "checkedAt", cache.checked_at) ||
      !readOptionalTime(root, "fetchedAt", cache.fetched_at) || !readOptionalString(root, "etag", cache.etag) ||
      !readOptionalString(root, "lastModified", cache.last_modified) ||
      !readOptionalString(root, "lastError", cache.last_error)) {
    return std::nullopt;
  }
  const QJsonValue items = root.value("items");
  if (!items.isArray() || std::cmp_greater(items.toArray().size(), holonight_packages_domain::kMaxNewsItems)) {
    return std::nullopt;
  }
  const QJsonArray rows = items.toArray();
  cache.items.reserve(static_cast<std::size_t>(rows.size()));
  for (const auto& value : rows) {
    auto item = parseItem(value);
    if (!item) {
      return std::nullopt;
    }
    cache.items.push_back(std::move(*item));
  }
  return cache;
}

QByteArray serialize(const NewsCache& cache) {
  QJsonObject root;
  root["schemaVersion"] = JsonNewsCacheStore::kSchemaVersion;
  root["enabled"] = cache.enabled;
  if (cache.checked_at) {
    root["checkedAt"] = formatTime(*cache.checked_at);
  }
  if (cache.fetched_at) {
    root["fetchedAt"] = formatTime(*cache.fetched_at);
  }
  if (!cache.etag.empty()) {
    root["etag"] = QString::fromStdString(cache.etag);
  }
  if (!cache.last_modified.empty()) {
    root["lastModified"] = QString::fromStdString(cache.last_modified);
  }
  if (!cache.last_error.empty()) {  // REQ-F-014: only while the last fetch failed
    root["lastError"] = QString::fromStdString(cache.last_error);
  }
  QJsonArray items;
  for (const NewsItem& item : cache.items) {  // REQ-F-013: exactly these four keys
    QJsonObject row;
    row["guid"] = QString::fromStdString(item.guid);
    row["title"] = QString::fromStdString(item.title);
    row["link"] = QString::fromStdString(item.link);
    row["pubDate"] = formatTime(item.published);
    items.append(row);
  }
  root["items"] = items;
  return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

NewsCacheLoad invalid() { return {.cache = std::nullopt, .state = NewsFileState::Invalid}; }
NewsCacheLoad absent() { return {.cache = std::nullopt, .state = NewsFileState::Absent}; }

}  // namespace

JsonNewsCacheStore::JsonNewsCacheStore(std::filesystem::path file, JsonNewsCacheStoreHooks hooks)
    : file_(std::move(file)), hooks_(std::move(hooks)) {}

std::expected<NewsCacheLoad, NewsStoreError> JsonNewsCacheStore::load() const {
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
    return std::unexpected(NewsStoreError{"cannot stat " + file_.string() + ": " + fs_error.message()});
  }
  if (!std::filesystem::is_regular_file(status)) {
    return invalid();
  }
  QFile input(QString::fromStdString(file_.string()));
  if (!input.open(QIODevice::ReadOnly)) {
    if (!input.exists()) {
      return absent();
    }
    return std::unexpected(NewsStoreError{"cannot read " + file_.string() + ": " + input.errorString().toStdString()});
  }
  const QByteArray bytes = input.read(static_cast<qint64>(kMaxFileBytes) + 1);
  auto parsed = parse(bytes);
  if (!parsed) {
    return invalid();
  }
  return NewsCacheLoad{.cache = std::move(parsed), .state = NewsFileState::Valid};
}

std::expected<void, NewsStoreError> JsonNewsCacheStore::save(const NewsCache& cache) {
  const QByteArray bytes = serialize(cache);
  if (!parse(bytes)) {
    return std::unexpected(NewsStoreError{"serialized news cache exceeds limits or violates the schema"});
  }
  auto written = writeFileAtomically(file_, ".arch-news-",
                                     std::span<const char>(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                                     hooks_.before_rename);
  if (!written) {
    return std::unexpected(NewsStoreError{std::move(written.error())});
  }
  return {};
}

}  // namespace holonight_packages_persistence
