#pragma once

#include "HelperProtocol.h"
#include "holonight_packages_domain/transaction_service.h"

#include <QDBusError>
#include <QDBusMessage>

#include <optional>
#include <string_view>

namespace helper_wire {

// Pure decoders: they never throw and never hand a raw helper string to the caller. A reply that cannot be trusted
// (wrong argument count or signature, an unparseable change) gives ServiceError::Kind::NoReply, which the flow shows
// as Unknown for Execute. An unknown status code gives InternalError with no names (REQ-F-047).
// `expected_action` is the wire name of the requested action ("install", "remove" or "install_local").
[[nodiscard]] holonight_packages_domain::PrepareReply decodePrepareReply(const QDBusMessage& reply,
                                                                         std::string_view expected_action);
// The reply of PrepareUpgrade: status, plan ID and the upgrade preview (system-upgrade REQ-F-019).
[[nodiscard]] holonight_packages_domain::PrepareReply decodePrepareUpgradeReply(const QDBusMessage& reply);
// The ProtocolVersion property read through org.freedesktop.DBus.Properties.Get.
[[nodiscard]] holonight_packages_domain::VersionReply decodeProtocolVersionReply(const QDBusMessage& reply);
[[nodiscard]] holonight_packages_domain::ExecuteReply decodeExecuteReply(const QDBusMessage& reply);
[[nodiscard]] holonight_packages_domain::CancelReply decodeCancelReply(const QDBusMessage& reply);
// GetPlanTotals: (status, t download_bytes, x size_change_bytes). A refusal is Refused with its code; an
// unknown-method error of an older helper is Rejected (install-provider-choice REQ-F-026).
[[nodiscard]] holonight_packages_domain::TotalsReply decodeTotalsReply(const QDBusMessage& reply);
[[nodiscard]] std::optional<holonight_packages_domain::ProgressUpdate> decodeProgress(const QString& phase,
                                                                                      uint current, uint total,
                                                                                      const QString& item);
// deterministic-advisor: the ExecutionFacts signal's arguments as domain facts with `reported` set; nullopt for a
// schema version this client does not know. Each list is clamped to kMaxExecutionFacts entries.
inline constexpr qsizetype kMaxExecutionFacts = 4096;
[[nodiscard]] std::optional<holonight_packages_domain::ExecutionFacts> decodeExecutionFacts(
    const ExecutionFactsWire& wire);
// Bus error -> ServiceError (DESIGN section 6.4).
[[nodiscard]] holonight_packages_domain::ServiceError classifyBusError(const QDBusError& error);

}  // namespace helper_wire
