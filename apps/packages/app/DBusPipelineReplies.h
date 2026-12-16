#pragma once

#include "BuildsProtocol.h"
#include "holonight_packages_domain/build_pipeline.h"

#include <QDBusMessage>
#include <QVariantList>

#include <expected>
#include <utility>

// aur-build-workflow DESIGN 5.1, aur-bulk-update DESIGN 5.1: the reply handling that the Builds and the Batches
// clients share. A timeout is an unknown outcome; a missing service or interface is "unavailable"; anything else (an
// InvalidArgument, a signature the decoder refuses) is a bad response.
namespace pipeline_replies {

[[nodiscard]] holonight_packages_domain::PipelineFailure failureOf(const QDBusMessage& reply);

// The reply as a decoded value; a decoder error is BadResponse.
template <typename T, typename Decode>
std::expected<T, holonight_packages_domain::PipelineFailure> decoded(const QDBusMessage& reply, Decode decode) {
  if (reply.type() != QDBusMessage::ReplyMessage) {
    return std::unexpected(failureOf(reply));
  }
  auto value = decode(reply.arguments());
  if (!value) {
    return std::unexpected(holonight_packages_domain::PipelineFailure::BadResponse);
  }
  return T(std::move(*value));
}

[[nodiscard]] std::expected<void, holonight_packages_domain::PipelineFailure> emptyReply(const QDBusMessage& reply);
[[nodiscard]] std::expected<holonight_packages_domain::BuildResult, holonight_packages_domain::PipelineFailure>
resultReply(const QDBusMessage& reply);

// BeginInstall (both interfaces): each descriptor is duplicated into a FileDescriptor that the GUI owns
// (close-on-exec); the Qt holder closes its own copy with the reply.
[[nodiscard]] std::expected<holonight_packages_domain::BuildBeginInstallReply,
                            holonight_packages_domain::PipelineFailure>
beginInstallReply(const QDBusMessage& reply);

}  // namespace pipeline_replies
