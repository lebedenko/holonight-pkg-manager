#pragma once

#include <QByteArray>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The JSON field helpers shared by the build and batch record stores (private to holonight_packages_build_store).
namespace holonight_packages_persistence::json_fields {

inline QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

inline QJsonArray textArray(const std::vector<std::string>& values) {
  QJsonArray array;
  for (const std::string& value : values) {
    array.append(text(value));
  }
  return array;
}

// JSON numbers are doubles: accept only integral values that a double holds exactly.
inline std::optional<std::int64_t> integer(const QJsonValue& value) {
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

inline std::optional<std::string> string(const QJsonObject& object, const char* key) {
  const QJsonValue value = object.value(QLatin1String(key));
  if (!value.isString()) {
    return std::nullopt;
  }
  return value.toString().toStdString();
}

inline std::optional<std::vector<std::string>> strings(const QJsonObject& object, const char* key) {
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
inline std::optional<QByteArray> readSmallFile(const std::filesystem::path& path, std::uint64_t limit) {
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

// A JSON object of at most `limit` bytes whose "schemaVersion" is `schema`.
inline std::optional<QJsonObject> readObject(const std::filesystem::path& path, std::uint64_t limit, int schema) {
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
  if (integer(object.value(QLatin1String("schemaVersion"))) != schema) {
    return std::nullopt;
  }
  return object;
}

}  // namespace holonight_packages_persistence::json_fields
