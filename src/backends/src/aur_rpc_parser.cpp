#include "holonight_packages_backends/aur_rpc_parser.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <cmath>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace holonight_packages_aur {
namespace {

using holonight_packages_domain::kMaxErrorBytes;
using holonight_packages_domain::truncateUtf8;

constexpr int kRpcVersion = 5;

// The first field found set with the wrong type; it rejects the whole response (REQ-F-048).
struct Walk {
  std::string_view malformed;

  void fail(std::string_view field) {
    if (malformed.empty()) {
      malformed = field;
    }
  }
};

bool isUnset(const QJsonValue& value) { return value.isUndefined() || value.isNull(); }

std::optional<std::int64_t> integerValue(const QJsonValue& value) {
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

std::optional<std::string> optionalString(Walk& walk, const QJsonObject& object, QLatin1StringView key,
                                          std::string_view field) {
  const QJsonValue value = object.value(key);
  if (isUnset(value)) {
    return std::nullopt;
  }
  if (!value.isString()) {
    walk.fail(field);
    return std::nullopt;
  }
  return value.toString().toStdString();
}

std::optional<std::int64_t> optionalInteger(Walk& walk, const QJsonObject& object, QLatin1StringView key,
                                            std::string_view field) {
  const QJsonValue value = object.value(key);
  if (isUnset(value)) {
    return std::nullopt;
  }
  auto number = integerValue(value);
  if (!number) {
    walk.fail(field);
  }
  return number;
}

std::optional<double> optionalNumber(Walk& walk, const QJsonObject& object, QLatin1StringView key,
                                     std::string_view field) {
  const QJsonValue value = object.value(key);
  if (isUnset(value)) {
    return std::nullopt;
  }
  if (!value.isDouble() || !std::isfinite(value.toDouble())) {
    walk.fail(field);
    return std::nullopt;
  }
  return value.toDouble();
}

std::vector<std::string> stringList(Walk& walk, const QJsonObject& object, QLatin1StringView key,
                                    std::string_view field) {
  const QJsonValue value = object.value(key);
  if (isUnset(value)) {
    return {};
  }
  if (!value.isArray()) {
    walk.fail(field);
    return {};
  }
  const QJsonArray array = value.toArray();
  std::vector<std::string> items;
  items.reserve(static_cast<std::size_t>(array.size()));
  for (const auto& item : array) {
    if (!item.isString()) {
      walk.fail(field);
      return {};
    }
    items.push_back(item.toString().toStdString());
  }
  return items;
}

// nullopt: the record lacks a required field and is dropped (REQ-F-050).
std::optional<AurPackage> parsePackage(Walk& walk, const QJsonValue& value) {
  if (!value.isObject()) {
    walk.fail("results");
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto name = optionalString(walk, object, QLatin1StringView("Name"), "Name");
  auto version = optionalString(walk, object, QLatin1StringView("Version"), "Version");
  AurPackage package{
      .package_base =
          optionalString(walk, object, QLatin1StringView("PackageBase"), "PackageBase").value_or(std::string{}),
      .description = optionalString(walk, object, QLatin1StringView("Description"), "Description"),
      .upstream_url = optionalString(walk, object, QLatin1StringView("URL"), "URL"),
      .maintainer = optionalString(walk, object, QLatin1StringView("Maintainer"), "Maintainer"),
      .num_votes = optionalInteger(walk, object, QLatin1StringView("NumVotes"), "NumVotes"),
      .popularity = optionalNumber(walk, object, QLatin1StringView("Popularity"), "Popularity"),
      .out_of_date = optionalInteger(walk, object, QLatin1StringView("OutOfDate"), "OutOfDate"),
      .first_submitted = optionalInteger(walk, object, QLatin1StringView("FirstSubmitted"), "FirstSubmitted"),
      .last_modified = optionalInteger(walk, object, QLatin1StringView("LastModified"), "LastModified"),
      .licenses = stringList(walk, object, QLatin1StringView("License"), "License"),
      .depends = stringList(walk, object, QLatin1StringView("Depends"), "Depends"),
      .make_depends = stringList(walk, object, QLatin1StringView("MakeDepends"), "MakeDepends"),
      .opt_depends = stringList(walk, object, QLatin1StringView("OptDepends"), "OptDepends"),
  };
  if (!name || name->empty() || !version || version->empty()) {
    return std::nullopt;
  }
  package.name = std::move(*name);
  package.version = std::move(*version);
  return package;
}

AurParseError rejected(std::string_view field) {
  return {.kind = AurParseError::Kind::Rejected, .text = "malformed response: " + std::string(field)};
}

std::expected<AurParsed, AurParseError> parseRoot(const QJsonObject& root, AurResponseType expected) {
  if (integerValue(root.value(QLatin1StringView("version"))) != kRpcVersion) {
    return std::unexpected(rejected("version"));
  }
  const QJsonValue type = root.value(QLatin1StringView("type"));
  if (!type.isString()) {
    return std::unexpected(rejected("type"));
  }
  const QString type_text = type.toString();
  if (type_text == QLatin1StringView("error")) {
    const QJsonValue error = root.value(QLatin1StringView("error"));
    if (!error.isString()) {
      return std::unexpected(rejected("error"));
    }
    return std::unexpected(AurParseError{
        .kind = AurParseError::Kind::AurError,
        .text = truncateUtf8(error.toString().toStdString(), kMaxErrorBytes),
    });
  }
  const QLatin1StringView wanted(expected == AurResponseType::Search ? "search" : "multiinfo");
  if (type_text != wanted) {
    return std::unexpected(rejected("type"));
  }
  if (!integerValue(root.value(QLatin1StringView("resultcount")))) {
    return std::unexpected(rejected("resultcount"));
  }
  const QJsonValue results = root.value(QLatin1StringView("results"));
  if (!results.isArray()) {
    return std::unexpected(rejected("results"));
  }
  const QJsonArray rows = results.toArray();
  AurParsed parsed;
  parsed.packages.reserve(static_cast<std::size_t>(rows.size()));
  Walk walk;
  for (const auto& row : rows) {
    auto package = parsePackage(walk, row);
    if (!walk.malformed.empty()) {
      return std::unexpected(rejected(walk.malformed));
    }
    if (package) {
      parsed.packages.push_back(std::move(*package));
    } else {
      ++parsed.dropped;
    }
  }
  return parsed;
}

}  // namespace

std::expected<AurParsed, AurParseError> parseAurResponse(const QByteArray& body, AurResponseType expected) {
  QJsonParseError error{};
  const QJsonDocument document = QJsonDocument::fromJson(body, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    return std::unexpected(rejected("not a JSON object"));
  }
  return parseRoot(document.object(), expected);
}

holonight_packages_domain::AurRecord toAurRecord(const AurPackage& package) {
  return {
      .name = package.name,
      .package_base = package.package_base,
      .version = package.version,
      .maintainer = package.maintainer,
      .out_of_date = package.out_of_date,
  };
}

}  // namespace holonight_packages_aur
