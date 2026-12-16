#pragma once

#include "BuildsProtocol.h"
#include "holonight_packages_domain/batch_pipeline.h"
#include "holonight_packages_domain/batch_types.h"

#include <QDBusArgument>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <expected>
#include <string>
#include <string_view>
#include <vector>

// aur-bulk-update (DESIGN 5.1): the wire of org.holonight.Packages1.Batches, shared by holonight-packaged
// (BatchesAdaptor) and the GUI (DBusBatchesClient). The result tuple, the artifact file tuple, the names list and the
// InvalidArgument error are those of the Builds interface (builds_wire).
namespace batches_wire {

inline constexpr std::string_view kInterfaceName = "org.holonight.Packages1.Batches";
inline constexpr uint kBatchesProtocolVersion = 1;

struct CandidateWire {  // (sasssbss)
  QString pkgbase;
  QStringList pkgnames;
  QString installed_version;
  QString aur_version;
  bool disabled = false;
  QString reason;
  QString reason_text;
};

struct MemberWire {  // (sasssssss)
  QString pkgbase;
  QStringList pkgnames;
  QString build;
  QString state;
  QString reason;
  QString reason_text;
  QString installed_version;
  QString new_version;
};

struct BatchWire {  // (sssssxxa(sasssssss)as)
  QString id;
  QString state;
  QString reason;
  QString reason_text;
  QString current;
  qint64 created_at = 0;
  qint64 ended_at = 0;
  QList<MemberWire> members;
  QStringList build_only;
};

struct MissingWire {  // (sas)
  QString name;
  QStringList members;
};

QDBusArgument& operator<<(QDBusArgument& argument, const CandidateWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, CandidateWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const MemberWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, MemberWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const BatchWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, BatchWire& value);
QDBusArgument& operator<<(QDBusArgument& argument, const MissingWire& value);
const QDBusArgument& operator>>(const QDBusArgument& argument, MissingWire& value);

// Idempotent; every encoder and decoder calls it (with the Builds types).
void registerBatchesWireTypes();

[[nodiscard]] CandidateWire toWire(const holonight_packages_domain::CandidateSummary& candidate);
[[nodiscard]] MemberWire toWire(const holonight_packages_domain::MemberSummary& member);
[[nodiscard]] BatchWire toWire(const holonight_packages_domain::BatchSummary& batch);
[[nodiscard]] MissingWire toWire(const holonight_packages_domain::MissingDependency& missing);

// nullopt for an unknown state. An unknown reason code decodes as BuildFailed with the service's text.
[[nodiscard]] holonight_packages_domain::CandidateSummary fromWire(const CandidateWire& wire);
[[nodiscard]] std::optional<holonight_packages_domain::MemberSummary> fromWire(const MemberWire& wire);
[[nodiscard]] std::optional<holonight_packages_domain::BatchSummary> fromWire(const BatchWire& wire);
[[nodiscard]] holonight_packages_domain::MissingDependency fromWire(const MissingWire& wire);

using builds_wire::WireError;

// The reply types are the domain's (BatchPipelinePort).
using BeginData = holonight_packages_domain::BatchBeginReply;
using ContinueData = holonight_packages_domain::BatchContinueReply;
using GetData = holonight_packages_domain::BatchGetReply;

// Encoders, in XML order. Result-only replies, BeginInstall and GetCleanup use the builds_wire encoders.
[[nodiscard]] QVariantList candidatesArguments(const std::vector<holonight_packages_domain::CandidateSummary>& rows);
[[nodiscard]] QVariantList beginArguments(const BeginData& reply);
[[nodiscard]] QVariantList continueArguments(const ContinueData& reply);
[[nodiscard]] QVariantList getArguments(const GetData& reply);
[[nodiscard]] QVariantList listArguments(const std::vector<holonight_packages_domain::BatchSummary>& batches);
[[nodiscard]] QVariantList batchChangedArguments(const holonight_packages_domain::BatchSummary& batch);

// Decoders: "malformed reply: <what>" for a wrong count, signature or enumeration string.
[[nodiscard]] std::expected<std::vector<holonight_packages_domain::CandidateSummary>, WireError>
candidatesFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<BeginData, WireError> beginFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<ContinueData, WireError> continueFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<GetData, WireError> getFromArguments(const QVariantList& arguments);
[[nodiscard]] std::expected<std::vector<holonight_packages_domain::BatchSummary>, WireError> listFromArguments(
    const QVariantList& arguments);
[[nodiscard]] std::expected<holonight_packages_domain::BatchSummary, WireError> batchChangedFromArguments(
    const QVariantList& arguments);

}  // namespace batches_wire

Q_DECLARE_METATYPE(batches_wire::CandidateWire)
Q_DECLARE_METATYPE(batches_wire::MemberWire)
Q_DECLARE_METATYPE(batches_wire::BatchWire)
Q_DECLARE_METATYPE(batches_wire::MissingWire)
