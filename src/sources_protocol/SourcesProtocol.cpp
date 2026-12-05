#include "SourcesProtocol.h"

#include <QDBusMetaType>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace sources_wire {

using holonight_packages_domain::ExternalDetails;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::RecordLink;
using holonight_packages_domain::RecordStatus;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_domain::SourceTrust;

namespace {

QString qs(const std::string& text) { return QString::fromStdString(text); }
std::string ss(const QString& text) { return text.toStdString(); }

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
  argument.beginArray();
  values.clear();
  while (!argument.atEnd()) {
    T value;
    argument >> value;
    values.push_back(value);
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

QString trustText(SourceTrust trust) {
  return trust == SourceTrust::Distribution ? QStringLiteral("distribution") : QStringLiteral("community");
}

std::optional<SourceTrust> parseTrust(const QString& text) {
  if (text == u"distribution") {
    return SourceTrust::Distribution;
  }
  if (text == u"community") {
    return SourceTrust::Community;
  }
  return std::nullopt;
}

std::optional<RecordStatus> parseStatus(const QString& text) {
  if (text == u"available") {
    return RecordStatus::Available;
  }
  if (text == u"unavailable") {
    return RecordStatus::Unavailable;
  }
  return std::nullopt;
}

SourceError badResponse(const char* what) {
  return {.code = SourceErrorCode::BadResponse, .message = std::string("malformed reply: ") + what, .retry_at = {}};
}

struct CodeName {
  SourceErrorCode code;
  const char* name;
};

constexpr auto kCodeNames = std::to_array<CodeName>({
    {.code = SourceErrorCode::UnknownSource, .name = "UnknownSource"},
    {.code = SourceErrorCode::LocalSource, .name = "LocalSource"},
    {.code = SourceErrorCode::Disabled, .name = "Disabled"},
    {.code = SourceErrorCode::Unavailable, .name = "Unavailable"},
    {.code = SourceErrorCode::InvalidArgument, .name = "InvalidArgument"},
    {.code = SourceErrorCode::NoDetails, .name = "NoDetails"},
    {.code = SourceErrorCode::NotFound, .name = "NotFound"},
    {.code = SourceErrorCode::Superseded, .name = "Superseded"},
    {.code = SourceErrorCode::RateLimited, .name = "RateLimited"},
    {.code = SourceErrorCode::Network, .name = "Network"},
    {.code = SourceErrorCode::BadResponse, .name = "BadResponse"},
    {.code = SourceErrorCode::Remote, .name = "Remote"},
});

QString prefix() { return QString::fromLatin1(kErrorPrefix.data(), static_cast<qsizetype>(kErrorPrefix.size())); }

}  // namespace

QDBusArgument& operator<<(QDBusArgument& argument, const SourceDescriptorWire& value) {
  argument.beginStructure();
  argument << value.id << value.label << value.available << value.unavailable_reason << value.trust << value.remote
           << value.has_details << value.can_install << value.trust_notice << value.updates_note << value.install_note;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, SourceDescriptorWire& value) {
  argument.beginStructure();
  argument >> value.id >> value.label >> value.available >> value.unavailable_reason >> value.trust >> value.remote >>
      value.has_details >> value.can_install >> value.trust_notice >> value.updates_note >> value.install_note;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const RecordLinkWire& value) {
  argument.beginStructure();
  argument << value.label << value.url;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, RecordLinkWire& value) {
  argument.beginStructure();
  argument >> value.label >> value.url;
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const RecordWire& value) {
  argument.beginStructure();
  argument << value.name << value.id << value.version << value.description << value.status << value.out_of_date
           << value.orphan << value.installed << value.trust << value.rank;
  writeList(argument, value.links);
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, RecordWire& value) {
  argument.beginStructure();
  argument >> value.name >> value.id >> value.version >> value.description >> value.status >> value.out_of_date >>
      value.orphan >> value.installed >> value.trust >> value.rank;
  readList(argument, value.links);
  argument.endStructure();
  return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const ExtraWire& value) {
  argument.beginStructure();
  argument << value.key << value.label << value.value;
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, ExtraWire& value) {
  argument.beginStructure();
  argument >> value.key >> value.label >> value.value;
  argument.endStructure();
  return argument;
}

void registerSourcesWireTypes() {
  static const bool registered = [] {
    qDBusRegisterMetaType<SourceDescriptorWire>();
    qDBusRegisterMetaType<QList<SourceDescriptorWire>>();
    qDBusRegisterMetaType<RecordLinkWire>();
    qDBusRegisterMetaType<QList<RecordLinkWire>>();
    qDBusRegisterMetaType<RecordWire>();
    qDBusRegisterMetaType<QList<RecordWire>>();
    qDBusRegisterMetaType<ExtraWire>();
    qDBusRegisterMetaType<QList<ExtraWire>>();
    return true;
  }();
  (void)registered;
}

SourceDescriptorWire toWire(const SourceDescriptor& descriptor) {
  return {
      .id = qs(descriptor.id),
      .label = qs(descriptor.label),
      .available = descriptor.available,
      .unavailable_reason = qs(descriptor.unavailable_reason),
      .trust = trustText(descriptor.trust),
      .remote = descriptor.remote,
      .has_details = descriptor.has_details,
      .can_install = descriptor.can_install,
      .trust_notice = qs(descriptor.trust_notice),
      .updates_note = qs(descriptor.updates_note),
      .install_note = qs(descriptor.install_note),
  };
}

RecordWire toWire(const ExternalRecord& record) {
  RecordWire wire{
      .name = qs(record.name),
      .id = qs(record.id),
      .version = qs(record.version),
      .description = qs(record.description),
      .status = record.status == RecordStatus::Available ? QStringLiteral("available") : QStringLiteral("unavailable"),
      .out_of_date = record.out_of_date,
      .orphan = record.orphan,
      .installed = record.installed,
      .trust = trustText(record.trust),
      .rank = record.rank,
      .links = {},
  };
  for (const RecordLink& link : record.links) {
    wire.links.push_back({.label = qs(link.label), .url = qs(link.url)});
  }
  return wire;
}

ExtraWire toWire(const RecordExtra& extra) {
  return {.key = qs(extra.key), .label = qs(extra.label), .value = qs(extra.value)};
}

QList<SourceDescriptorWire> toWire(const std::vector<SourceDescriptor>& list) {
  registerSourcesWireTypes();
  QList<SourceDescriptorWire> wire;
  wire.reserve(static_cast<qsizetype>(list.size()));
  for (const SourceDescriptor& descriptor : list) {
    wire.push_back(toWire(descriptor));
  }
  return wire;
}

std::optional<SourceDescriptor> fromWire(const SourceDescriptorWire& wire) {
  const auto trust = parseTrust(wire.trust);
  if (!trust || wire.id.isEmpty()) {
    return std::nullopt;
  }
  return SourceDescriptor{
      .id = ss(wire.id),
      .label = ss(wire.label),
      .available = wire.available,
      .unavailable_reason = ss(wire.unavailable_reason),
      .trust = *trust,
      .remote = wire.remote,
      .has_details = wire.has_details,
      .can_install = wire.can_install,
      .trust_notice = ss(wire.trust_notice),
      .updates_note = ss(wire.updates_note),
      .install_note = ss(wire.install_note),
  };
}

std::optional<ExternalRecord> fromWire(const RecordWire& wire) {
  const auto trust = parseTrust(wire.trust);
  const auto status = parseStatus(wire.status);
  if (!trust || !status) {
    return std::nullopt;
  }
  ExternalRecord record{
      .name = ss(wire.name),
      .id = ss(wire.id),
      .version = ss(wire.version),
      .description = ss(wire.description),
      .status = *status,
      .out_of_date = wire.out_of_date,
      .orphan = wire.orphan,
      .installed = wire.installed,
      .trust = *trust,
      .rank = wire.rank,
      .links = {},
  };
  for (const RecordLinkWire& link : wire.links) {
    record.links.push_back({.label = ss(link.label), .url = ss(link.url)});
  }
  return record;
}

RecordExtra fromWire(const ExtraWire& wire) {
  return {.key = ss(wire.key), .label = ss(wire.label), .value = ss(wire.value)};
}

std::optional<std::vector<SourceDescriptor>> descriptorsFromVariant(const QVariant& value) {
  registerSourcesWireTypes();
  const auto wire = complexArgument<QList<SourceDescriptorWire>>(value);
  if (!wire) {
    return std::nullopt;
  }
  std::vector<SourceDescriptor> descriptors;
  descriptors.reserve(static_cast<std::size_t>(wire->size()));
  for (const SourceDescriptorWire& item : *wire) {
    auto descriptor = fromWire(item);
    if (!descriptor) {
      return std::nullopt;
    }
    descriptors.push_back(std::move(*descriptor));
  }
  return descriptors;
}

std::expected<ExternalSearchResult, SourceError> searchResultFromArguments(const QVariantList& arguments) {
  registerSourcesWireTypes();
  if (arguments.size() != 2 || arguments[1].metaType() != QMetaType::fromType<uint>()) {
    return std::unexpected(badResponse("Search arguments"));
  }
  const auto wire = complexArgument<QList<RecordWire>>(arguments[0]);
  if (!wire) {
    return std::unexpected(badResponse("Search records"));
  }
  ExternalSearchResult result{.records = {}, .dropped = arguments[1].toUInt()};
  result.records.reserve(static_cast<std::size_t>(wire->size()));
  for (const RecordWire& item : *wire) {
    auto record = fromWire(item);
    if (!record) {
      return std::unexpected(badResponse("Search record"));
    }
    result.records.push_back(std::move(*record));
  }
  return result;
}

std::expected<ExternalDetails, SourceError> detailsFromArguments(const QVariantList& arguments) {
  registerSourcesWireTypes();
  if (arguments.size() != 2) {
    return std::unexpected(badResponse("Details arguments"));
  }
  const auto record_wire = complexArgument<RecordWire>(arguments[0]);
  const auto extras_wire = complexArgument<QList<ExtraWire>>(arguments[1]);
  if (!record_wire || !extras_wire) {
    return std::unexpected(badResponse("Details record"));
  }
  auto record = fromWire(*record_wire);
  if (!record) {
    return std::unexpected(badResponse("Details record"));
  }
  ExternalDetails details{.record = std::move(*record), .extras = {}};
  details.extras.reserve(static_cast<std::size_t>(extras_wire->size()));
  for (const ExtraWire& extra : *extras_wire) {
    details.extras.push_back(fromWire(extra));
  }
  return details;
}

QVariantList searchResultArguments(const ExternalSearchResult& result) {
  registerSourcesWireTypes();
  QList<RecordWire> records;
  records.reserve(static_cast<qsizetype>(result.records.size()));
  for (const ExternalRecord& record : result.records) {
    records.push_back(toWire(record));
  }
  return {QVariant::fromValue(records), QVariant::fromValue(uint{result.dropped})};
}

QVariantList detailsArguments(const ExternalDetails& details) {
  registerSourcesWireTypes();
  QList<ExtraWire> extras;
  extras.reserve(static_cast<qsizetype>(details.extras.size()));
  for (const RecordExtra& extra : details.extras) {
    extras.push_back(toWire(extra));
  }
  return {QVariant::fromValue(toWire(details.record)), QVariant::fromValue(extras)};
}

QString errorName(SourceErrorCode code) {
  const auto* found = std::ranges::find(kCodeNames, code, &CodeName::code);
  return prefix() + QString::fromLatin1(found != kCodeNames.end() ? found->name : "Unavailable");
}

QString errorMessage(const SourceError& error) {
  if (error.code == SourceErrorCode::RateLimited) {
    QString message = QStringLiteral("retry-at=%1").arg(error.retry_at.value_or(0));
    if (!error.message.empty()) {
      message += u' ' + qs(error.message);
    }
    return message;
  }
  return qs(error.message);
}

std::optional<SourceError> fromDBusError(const QString& name, const QString& message) {
  if (!name.startsWith(prefix())) {
    return std::nullopt;
  }
  const QString code_name = name.mid(prefix().size());
  const auto* found = std::ranges::find_if(
      kCodeNames, [&code_name](const CodeName& entry) { return code_name == QLatin1StringView(entry.name); });
  if (found == kCodeNames.end()) {
    return SourceError{.code = SourceErrorCode::BadResponse, .message = ss(message), .retry_at = {}};
  }
  SourceError error{.code = found->code, .message = ss(message), .retry_at = {}};
  if (error.code == SourceErrorCode::RateLimited) {
    static constexpr std::string_view kRetryAt = "retry-at=";
    const std::string text = ss(message);
    if (text.starts_with(kRetryAt)) {
      const auto space = text.find(' ');
      const std::string number =
          text.substr(kRetryAt.size(), space == std::string::npos ? std::string::npos : space - kRetryAt.size());
      std::int64_t retry_at = 0;
      const char* const end = std::to_address(number.end());
      const auto parsed = std::from_chars(number.data(), end, retry_at);
      if (!number.empty() && parsed.ec == std::errc{} && parsed.ptr == end) {
        error.retry_at = retry_at;
      }
      error.message = space == std::string::npos ? std::string{} : text.substr(space + 1);
    }
  }
  return error;
}

}  // namespace sources_wire
