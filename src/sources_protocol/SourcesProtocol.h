#pragma once

#include "holonight_packages_domain/external_source.h"

#include <QDBusArgument>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QVariant>
#include <QVariantList>

#include <expected>
#include <optional>
#include <string_view>
#include <vector>

// external-sources-aur (DESIGN 5.1, 5.2): the wire of org.holonight.Packages1.Sources, shared by holonight-packaged
// (SourcesAdaptor) and the GUI (DBusSourcesClient) so both sides encode and decode through the same code.
namespace sources_wire {

inline constexpr std::string_view kInterfaceName = "org.holonight.Packages1.Sources";
inline constexpr uint kProtocolVersion = 1;
inline constexpr std::string_view kErrorPrefix = "org.holonight.Packages1.Error.";

struct SourceDescriptorWire {  // (ssbssbbbsss)
  QString id;
  QString label;
  bool available = false;
  QString unavailable_reason;
  QString trust;  // "distribution" or "community"
  bool remote = false;
  bool has_details = false;
  bool can_install = false;
  QString trust_notice;
  QString updates_note;
  QString install_note;
};

struct RecordLinkWire {  // (ss)
  QString label;
  QString url;
};

struct RecordWire {  // (sssssbbbsda(ss))
  QString name;
  QString id;
  QString version;
  QString description;
  QString status;  // "available" or "unavailable"
  bool out_of_date = false;
  bool orphan = false;
  bool installed = false;
  QString trust;
  double rank = 0.0;
  QList<RecordLinkWire> links;
};

struct ExtraWire {  // (sss)
  QString key;
  QString label;
  QString value;
};

QDBusArgument& operator<<(QDBusArgument& argument, const SourceDescriptorWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, SourceDescriptorWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const RecordLinkWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, RecordLinkWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const RecordWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, RecordWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const ExtraWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, ExtraWire& value);

// Idempotent. The decoders, the argument builders and the list toWire call it; register before marshalling a
// wire struct built by hand.
void registerSourcesWireTypes();

[[nodiscard]] SourceDescriptorWire toWire(const holonight_packages_domain::SourceDescriptor& descriptor);
[[nodiscard]] RecordWire toWire(const holonight_packages_domain::ExternalRecord& record);
[[nodiscard]] ExtraWire toWire(const holonight_packages_domain::RecordExtra& extra);
[[nodiscard]] QList<SourceDescriptorWire> toWire(const std::vector<holonight_packages_domain::SourceDescriptor>& list);

// nullopt for an unknown enumeration string.
[[nodiscard]] std::optional<holonight_packages_domain::SourceDescriptor> fromWire(const SourceDescriptorWire& wire);
[[nodiscard]] std::optional<holonight_packages_domain::ExternalRecord> fromWire(const RecordWire& wire);
[[nodiscard]] holonight_packages_domain::RecordExtra fromWire(const ExtraWire& wire);

// Decoders of replies and signals as they arrive: a QDBusArgument from the bus, or the registered type in-process.
// None throws; a wrong argument count, signature or enumeration string is a BadResponse (DESIGN 5.1).
[[nodiscard]] std::optional<std::vector<holonight_packages_domain::SourceDescriptor>> descriptorsFromVariant(
    const QVariant& value);
[[nodiscard]] std::expected<holonight_packages_domain::ExternalSearchResult, holonight_packages_domain::SourceError>
searchResultFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<holonight_packages_domain::ExternalDetails, holonight_packages_domain::SourceError>
detailsFromArguments(const QVariantList& arguments);

// The reply arguments of Search and Details.
[[nodiscard]] QVariantList searchResultArguments(const holonight_packages_domain::ExternalSearchResult& result);
[[nodiscard]] QVariantList detailsArguments(const holonight_packages_domain::ExternalDetails& details);

// Errors: "org.holonight.Packages1.Error.<Code>". A RateLimited message starts with "retry-at=<Unix seconds>",
// followed by a space and the reason when there is one.
[[nodiscard]] QString errorName(holonight_packages_domain::SourceErrorCode code);
[[nodiscard]] QString errorMessage(const holonight_packages_domain::SourceError& error);
// nullopt for an error name outside the prefix (UnknownMethod, ServiceUnknown, NoReply ...): the caller decides.
[[nodiscard]] std::optional<holonight_packages_domain::SourceError> fromDBusError(const QString& name,
                                                                                  const QString& message);

}  // namespace sources_wire

Q_DECLARE_METATYPE(sources_wire::SourceDescriptorWire)
Q_DECLARE_METATYPE(sources_wire::RecordLinkWire)
Q_DECLARE_METATYPE(sources_wire::RecordWire)
Q_DECLARE_METATYPE(sources_wire::ExtraWire)
