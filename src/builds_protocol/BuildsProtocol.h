#pragma once

#include "holonight_packages_domain/build_pipeline.h"
#include "holonight_packages_domain/build_types.h"

#include <QDBusArgument>
#include <QDBusUnixFileDescriptor>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QVariant>
#include <QVariantList>

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// aur-build-workflow (DESIGN 5.1): the wire of org.holonight.Packages1.Builds, shared by holonight-packaged
// (BuildsAdaptor) and the GUI (DBusBuildsClient) so both sides encode and decode through the same code.
namespace builds_wire {

inline constexpr std::string_view kInterfaceName = "org.holonight.Packages1.Builds";
inline constexpr uint kProtocolVersion = 1;
// The only D-Bus error of the interface: a malformed argument (DESIGN 5.1). Refusals are normal replies.
inline constexpr std::string_view kInvalidArgumentError = "org.holonight.Packages1.Error.InvalidArgument";

struct ResultWire {  // (ss)
  QString code;
  QString text;
};

struct SummaryWire {  // (ssssssssbxx)
  QString id;
  QString pkgbase;
  QString pkgname;
  QString kind;
  QString state;
  QString reason;
  QString reason_text;
  QString commit;
  bool approved = false;
  qint64 started_at = 0;
  qint64 ended_at = 0;
};

struct DependencyWire {  // (sssss)
  QString text;
  QString kind;
  QString klass;
  QString repository;
  QString target;
};

struct OutputWire {  // (ssssbbt)
  QString pkgname;
  QString version;
  QString arch;
  QString kind;
  bool preselected = false;
  bool installed = false;
  quint64 size = 0;
};

struct ReviewFileWire {  // (ssstss)
  QString path;
  QString kind;
  QString change;
  quint64 size = 0;
  QString sha256;
  QString detail;
};

struct LogLineWire {  // (ts)
  quint64 sequence = 0;
  QString text;
};

struct ArtifactFileWire {  // (sssssh)
  QString pkgname;
  QString pkgbase;
  QString version;
  QString arch;
  QString sha256;
  QDBusUnixFileDescriptor descriptor;
};

QDBusArgument& operator<<(QDBusArgument& argument, const ResultWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, ResultWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const SummaryWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, SummaryWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const DependencyWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, DependencyWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const OutputWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, OutputWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const ReviewFileWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, ReviewFileWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const LogLineWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, LogLineWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const ArtifactFileWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, ArtifactFileWire& value);

// Idempotent; every encoder and decoder calls it.
void registerBuildsWireTypes();

// Domain to wire. A summary is a BuildRecord without its private parts, with the reason text.
[[nodiscard]] ResultWire toWire(const holonight_packages_domain::BuildResult& result);
[[nodiscard]] SummaryWire toWire(const holonight_packages_domain::BuildSummary& summary);
[[nodiscard]] DependencyWire toWire(const holonight_packages_domain::DependencyEntry& dependency);
[[nodiscard]] OutputWire toWire(const holonight_packages_domain::BuildOutput& output);
[[nodiscard]] ReviewFileWire toWire(const holonight_packages_domain::ReviewFileInfo& file);
[[nodiscard]] LogLineWire toWire(const holonight_packages_domain::BuildLogLine& line);

// Wire to domain. nullopt for an unknown kind, state or class. A reason code that this side does not know decodes as
// BuildFailed with the service's text, so a newer service still shows its own message (DESIGN 5.1).
[[nodiscard]] holonight_packages_domain::BuildResult fromWire(const ResultWire& wire);
[[nodiscard]] std::optional<holonight_packages_domain::BuildSummary> fromWire(const SummaryWire& wire);
[[nodiscard]] std::optional<holonight_packages_domain::DependencyEntry> fromWire(const DependencyWire& wire);
[[nodiscard]] std::optional<holonight_packages_domain::BuildOutput> fromWire(const OutputWire& wire);
[[nodiscard]] holonight_packages_domain::ReviewFileInfo fromWire(const ReviewFileWire& wire);
[[nodiscard]] holonight_packages_domain::BuildLogLine fromWire(const LogLineWire& wire);

// The decoded replies. Each decoder takes the reply arguments as they arrive (a QDBusArgument from the bus, or the
// registered type in-process). None throws; a wrong argument count, signature or enumeration string gives the error
// text "malformed reply: <what>", which the client reports as BadResponse.
using WireError = std::string;

using PlanReplyData = holonight_packages_domain::BuildPlanReply;
using ReviewFilesData = holonight_packages_domain::BuildReviewFilesReply;
using ReviewTextData = holonight_packages_domain::BuildReviewTextReply;
using AttachData = holonight_packages_domain::BuildAttachReply;
using ArtifactsData = holonight_packages_domain::BuildArtifactsReply;
using StateChangedData = holonight_packages_domain::BuildStateChange;
using LogLineData = holonight_packages_domain::BuildLogEvent;

// BeginInstall as it arrives: the descriptors still in Qt's holder. The client duplicates each into a FileDescriptor.
struct ArtifactDescriptor {
  std::string pkgname;
  std::string pkgbase;
  std::string version;
  std::string arch;
  std::string sha256;
  QDBusUnixFileDescriptor descriptor;
};

struct BeginInstallData {
  holonight_packages_domain::BuildResult result;
  std::vector<ArtifactDescriptor> files;
};

// Encoders: the reply arguments of each method and the arguments of each signal, in XML order.
[[nodiscard]] QVariantList planArguments(const PlanReplyData& reply);
[[nodiscard]] QVariantList reviewFilesArguments(const ReviewFilesData& reply);
[[nodiscard]] QVariantList reviewTextArguments(const ReviewTextData& reply);
[[nodiscard]] QVariantList resultArguments(const holonight_packages_domain::BuildResult& result);
[[nodiscard]] QVariantList attachArguments(const AttachData& reply);
[[nodiscard]] QVariantList listArguments(const std::vector<holonight_packages_domain::BuildSummary>& builds);
[[nodiscard]] QVariantList artifactsArguments(const ArtifactsData& reply);
[[nodiscard]] QVariantList beginInstallArguments(const holonight_packages_domain::BuildResult& result,
                                                 const QList<ArtifactFileWire>& files);
[[nodiscard]] QVariantList namesArguments(const std::vector<std::string>& names);
[[nodiscard]] QVariantList stateChangedArguments(const StateChangedData& change);
[[nodiscard]] QVariantList logLineArguments(const LogLineData& line);

// Decoders.
[[nodiscard]] std::expected<PlanReplyData, WireError> planFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<ReviewFilesData, WireError> reviewFilesFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<ReviewTextData, WireError> reviewTextFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<holonight_packages_domain::BuildResult, WireError> resultFromArguments(
    const QVariantList& arguments);
[[nodiscard]] std::expected<AttachData, WireError> attachFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<std::vector<holonight_packages_domain::BuildSummary>, WireError> listFromArguments(
    const QVariantList& arguments);
[[nodiscard]] std::expected<ArtifactsData, WireError> artifactsFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<BeginInstallData, WireError> beginInstallFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<std::vector<std::string>, WireError> namesFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<StateChangedData, WireError> stateChangedFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<LogLineData, WireError> logLineFromArguments(const QVariantList& arguments);

}  // namespace builds_wire

Q_DECLARE_METATYPE(builds_wire::ResultWire)
Q_DECLARE_METATYPE(builds_wire::SummaryWire)
Q_DECLARE_METATYPE(builds_wire::DependencyWire)
Q_DECLARE_METATYPE(builds_wire::OutputWire)
Q_DECLARE_METATYPE(builds_wire::ReviewFileWire)
Q_DECLARE_METATYPE(builds_wire::LogLineWire)
Q_DECLARE_METATYPE(builds_wire::ArtifactFileWire)
