#include "DBusPipelineReplies.h"

#include <fcntl.h>
#include <memory>

namespace pipeline_replies {

using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::PipelineFailure;

PipelineFailure failureOf(const QDBusMessage& reply) {
  const QString name = reply.errorName();
  if (name == u"org.freedesktop.DBus.Error.NoReply" || name == u"org.freedesktop.DBus.Error.Timeout" ||
      name == u"org.freedesktop.DBus.Error.TimedOut") {
    return PipelineFailure::Timeout;
  }
  if (name == u"org.freedesktop.DBus.Error.ServiceUnknown" || name == u"org.freedesktop.DBus.Error.NameHasNoOwner" ||
      name == u"org.freedesktop.DBus.Error.UnknownObject" || name == u"org.freedesktop.DBus.Error.UnknownInterface" ||
      name == u"org.freedesktop.DBus.Error.UnknownMethod" || name == u"org.freedesktop.DBus.Error.Disconnected") {
    return PipelineFailure::Unavailable;
  }
  return PipelineFailure::BadResponse;
}

std::expected<void, PipelineFailure> emptyReply(const QDBusMessage& reply) {
  if (reply.type() != QDBusMessage::ReplyMessage) {
    return std::unexpected(failureOf(reply));
  }
  return {};
}

std::expected<BuildResult, PipelineFailure> resultReply(const QDBusMessage& reply) {
  return decoded<BuildResult>(reply, builds_wire::resultFromArguments);
}

std::expected<BuildBeginInstallReply, PipelineFailure> beginInstallReply(const QDBusMessage& reply) {
  auto data = decoded<builds_wire::BeginInstallData>(reply, builds_wire::beginInstallFromArguments);
  if (!data) {
    return std::unexpected(data.error());
  }
  BuildBeginInstallReply result{.result = data->result, .files = {}};
  result.files.reserve(data->files.size());
  for (const auto& file : data->files) {
    const int copy = file.descriptor.isValid() ? ::fcntl(file.descriptor.fileDescriptor(), F_DUPFD_CLOEXEC, 0) : -1;
    if (copy < 0) {
      return std::unexpected(PipelineFailure::BadResponse);
    }
    result.files.push_back({
        .pkgname = file.pkgname,
        .pkgbase = file.pkgbase,
        .version = file.version,
        .arch = file.arch,
        .sha256 = file.sha256,
        .descriptor = std::make_shared<const holonight_packages_domain::FileDescriptor>(copy),
    });
  }
  return result;
}

}  // namespace pipeline_replies
