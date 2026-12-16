#include "DBusBuildsClient.h"

#include "BuildsProtocol.h"
#include "DBusOwnerTracker.h"
#include "DBusPipelineReplies.h"

#include <QDBusArgument>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QMetaObject>
#include <QVariantMap>

#include <memory>
#include <utility>

using holonight_packages_domain::BuildAttachReply;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildReviewFilesReply;
using holonight_packages_domain::BuildReviewTextReply;
using holonight_packages_domain::BuildSummary;
using holonight_packages_domain::PipelineFailure;

namespace {

constexpr auto kServiceName = "org.holonight.Packages1";
constexpr auto kObjectPath = "/org/holonight/Packages1";
constexpr auto kProperties = "org.freedesktop.DBus.Properties";

QString interfaceName() {
  return QString::fromLatin1(builds_wire::kInterfaceName.data(),
                             static_cast<qsizetype>(builds_wire::kInterfaceName.size()));
}

QString text(const std::string& value) { return QString::fromStdString(value); }

using pipeline_replies::beginInstallReply;
using pipeline_replies::decoded;
using pipeline_replies::emptyReply;
using pipeline_replies::resultReply;

}  // namespace

DBusBuildsClient::DBusBuildsClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, QObject* parent)
    : DBusBuildsClient(std::move(tracker), std::move(sender), Timeouts{}, parent) {}

DBusBuildsClient::DBusBuildsClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, Timeouts timeouts,
                                   QObject* parent)
    : QObject(parent), tracker_(std::move(tracker)), sender_(std::move(sender)), timeouts_(timeouts) {
  builds_wire::registerBuildsWireTypes();
  if (!sender_) {
    sender_ = [connection = tracker_->connection()](const QDBusMessage& message, int timeout_ms) mutable {
      return connection.asyncCall(message, timeout_ms);
    };
  }
  connect(tracker_.get(), &DBusOwnerTracker::changed, this, &DBusBuildsClient::onOwnerChanged);
  onOwnerChanged();
}

DBusBuildsClient::~DBusBuildsClient() { unsubscribe(); }

void DBusBuildsClient::onOwnerChanged() {
  unsubscribe();
  setAvailable(false);
  if (tracker_->owner().isEmpty()) {
    return;
  }
  // ProtocolVersion first: a service without the Builds interface or with another version has no builds.
  QDBusMessage get_all = QDBusMessage::createMethodCall(tracker_->owner(), QLatin1String(kObjectPath),
                                                        QLatin1String(kProperties), QStringLiteral("GetAll"));
  get_all.setAutoStartService(false);
  get_all << interfaceName();
  send(get_all, timeouts_.status_ms, [this, generation = tracker_->generation()](const QDBusMessage& reply) {
    if (tracker_->generation() != generation || reply.type() != QDBusMessage::ReplyMessage ||
        reply.arguments().size() != 1) {
      return;
    }
    const auto properties = qdbus_cast<QVariantMap>(reply.arguments().first());
    const QVariant version = properties.value(QStringLiteral("ProtocolVersion"));
    if (version.metaType() != QMetaType::fromType<uint>() || version.toUInt() != builds_wire::kProtocolVersion) {
      return;
    }
    subscribe();
    setAvailable(true);  // the flow lists the builds and attaches again (REQ-F-038)
  });
}

void DBusBuildsClient::setAvailable(bool available) {
  if (available == available_) {
    return;
  }
  available_ = available;
  emitAvailability(available);
}

QDBusMessage DBusBuildsClient::methodCall(const QString& method, const QVariantList& arguments) const {
  const QString destination = tracker_->owner().isEmpty() ? QLatin1String(kServiceName) : tracker_->owner();
  QDBusMessage message =
      QDBusMessage::createMethodCall(destination, QLatin1String(kObjectPath), interfaceName(), method);
  message.setArguments(arguments);
  message.setAutoStartService(false);
  return message;
}

void DBusBuildsClient::send(const QDBusMessage& message, int timeout_ms,
                            std::function<void(const QDBusMessage&)> done) {
  auto watcher = std::make_unique<QDBusPendingCallWatcher>(sender_(message, timeout_ms), this);
  connect(watcher.get(), &QDBusPendingCallWatcher::finished, this,
          [done = std::move(done)](QDBusPendingCallWatcher* finished) {
            finished->deleteLater();
            done(finished->reply());
          });
  static_cast<void>(watcher.release());  // the QObject parent owns the pending call
}

template <typename T>
void DBusBuildsClient::refuse(Done<T> done, PipelineFailure failure) {
  // Never inside the call (BuildPipelinePort).
  QMetaObject::invokeMethod(
      this, [done = std::move(done), failure] { done(std::unexpected(failure)); }, Qt::QueuedConnection);
}

template <typename T>
void DBusBuildsClient::call(const QString& method, const QVariantList& arguments, int timeout_ms, bool auto_start,
                            const Decoder<T>& decode, Done<T> done) {
  // Without a version-1 Builds interface only the activating call goes out.
  if (!available_ && !(auto_start && tracker_->owner().isEmpty())) {
    refuse(std::move(done), PipelineFailure::Unavailable);
    return;
  }
  QDBusMessage message = methodCall(method, arguments);
  message.setAutoStartService(auto_start && tracker_->owner().isEmpty());  // only to activate the service
  send(message, timeout_ms, [decode, done = std::move(done)](const QDBusMessage& reply) { done(decode(reply)); });
}

void DBusBuildsClient::checkToolchain(Done<std::vector<std::string>> done) {
  call<std::vector<std::string>>(
      QStringLiteral("CheckToolchain"), {}, timeouts_.status_ms, true,
      [](const QDBusMessage& reply) {
        return decoded<std::vector<std::string>>(reply, builds_wire::namesFromArguments);
      },
      std::move(done));
}

void DBusBuildsClient::plan(const std::string& pkgname, holonight_packages_domain::BuildKind intent,
                            Done<BuildPlanReply> done) {
  call<BuildPlanReply>(
      QStringLiteral("Plan"), {text(pkgname), text(std::string(holonight_packages_domain::buildKindName(intent)))},
      timeouts_.plan_ms, false,
      [](const QDBusMessage& reply) { return decoded<BuildPlanReply>(reply, builds_wire::planFromArguments); },
      std::move(done));
}

void DBusBuildsClient::reviewPlan(const holonight_packages_domain::BuildRef& build, Done<BuildPlanReply> done) {
  call<BuildPlanReply>(
      QStringLiteral("GetReviewPlan"), {text(build)}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) { return decoded<BuildPlanReply>(reply, builds_wire::planFromArguments); },
      std::move(done));
}

void DBusBuildsClient::reviewFiles(const holonight_packages_domain::BuildRef& build, Done<BuildReviewFilesReply> done) {
  call<BuildReviewFilesReply>(
      QStringLiteral("GetReviewFiles"), {text(build)}, timeouts_.review_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<BuildReviewFilesReply>(reply, builds_wire::reviewFilesFromArguments);
      },
      std::move(done));
}

void DBusBuildsClient::reviewText(const holonight_packages_domain::BuildRef& build, std::uint32_t index, bool diff,
                                  Done<BuildReviewTextReply> done) {
  call<BuildReviewTextReply>(
      QStringLiteral("GetReviewText"),
      {text(build), QVariant::fromValue(uint{index}), diff ? QStringLiteral("diff") : QStringLiteral("file")},
      timeouts_.review_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<BuildReviewTextReply>(reply, builds_wire::reviewTextFromArguments);
      },
      std::move(done));
}

void DBusBuildsClient::approve(const holonight_packages_domain::BuildRef& build, const std::string& commit,
                               Done<BuildResult> done) {
  call<BuildResult>(QStringLiteral("Approve"), {text(build), text(commit)}, timeouts_.status_ms, false, resultReply,
                    std::move(done));
}

void DBusBuildsClient::start(const holonight_packages_domain::BuildRef& build, Done<BuildResult> done) {
  call<BuildResult>(QStringLiteral("Start"), {text(build)}, timeouts_.start_ms, false, resultReply, std::move(done));
}

void DBusBuildsClient::cancel(const holonight_packages_domain::BuildRef& build, Done<BuildResult> done) {
  call<BuildResult>(QStringLiteral("Cancel"), {text(build)}, timeouts_.cancel_ms, false, resultReply, std::move(done));
}

void DBusBuildsClient::attach(const holonight_packages_domain::BuildRef& build, std::uint64_t after,
                              Done<BuildAttachReply> done) {
  call<BuildAttachReply>(
      QStringLiteral("Attach"), {text(build), QVariant::fromValue(qulonglong{after})}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) { return decoded<BuildAttachReply>(reply, builds_wire::attachFromArguments); },
      std::move(done));
}

void DBusBuildsClient::detach(const holonight_packages_domain::BuildRef& build, Done<void> done) {
  call<void>(QStringLiteral("Detach"), {text(build)}, timeouts_.status_ms, false, emptyReply, std::move(done));
}

void DBusBuildsClient::list(Done<std::vector<BuildSummary>> done) {
  call<std::vector<BuildSummary>>(
      QStringLiteral("ListBuilds"), {}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<std::vector<BuildSummary>>(reply, builds_wire::listFromArguments);
      },
      std::move(done));
}

void DBusBuildsClient::artifacts(const holonight_packages_domain::BuildRef& build,
                                 Done<holonight_packages_domain::BuildArtifactsReply> done) {
  call<holonight_packages_domain::BuildArtifactsReply>(
      QStringLiteral("GetArtifacts"), {text(build)}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<holonight_packages_domain::BuildArtifactsReply>(reply, builds_wire::artifactsFromArguments);
      },
      std::move(done));
}

void DBusBuildsClient::beginInstall(const holonight_packages_domain::BuildRef& build,
                                    const std::vector<std::string>& selected, Done<BuildBeginInstallReply> done) {
  QStringList names;
  names.reserve(static_cast<qsizetype>(selected.size()));
  for (const std::string& name : selected) {
    names.push_back(text(name));
  }
  call<BuildBeginInstallReply>(QStringLiteral("BeginInstall"), {text(build), names}, timeouts_.status_ms, false,
                               beginInstallReply, std::move(done));
}

void DBusBuildsClient::endInstall(const holonight_packages_domain::BuildRef& build,
                                  holonight_packages_domain::InstallOutcome outcome, Done<BuildResult> done) {
  call<BuildResult>(QStringLiteral("EndInstall"),
                    {text(build), text(std::string(holonight_packages_domain::installOutcomeName(outcome)))},
                    timeouts_.status_ms, false, resultReply, std::move(done));
}

void DBusBuildsClient::discard(const holonight_packages_domain::BuildRef& build, Done<BuildResult> done) {
  call<BuildResult>(QStringLiteral("Discard"), {text(build)}, timeouts_.status_ms, false, resultReply, std::move(done));
}

void DBusBuildsClient::cleanup(const holonight_packages_domain::BuildRef& build, Done<std::vector<std::string>> done) {
  call<std::vector<std::string>>(
      QStringLiteral("GetCleanup"), {text(build)}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<std::vector<std::string>>(reply, builds_wire::namesFromArguments);
      },
      std::move(done));
}

void DBusBuildsClient::dismissCleanup(const holonight_packages_domain::BuildRef& build, Done<void> done) {
  call<void>(QStringLiteral("DismissCleanup"), {text(build)}, timeouts_.status_ms, false, emptyReply, std::move(done));
}

void DBusBuildsClient::onStateChanged(const QDBusMessage& message) {
  if (message.service() != tracker_->owner()) {
    return;
  }
  if (auto change = builds_wire::stateChangedFromArguments(message.arguments())) {
    emitStateChanged(*change);
  }
}

void DBusBuildsClient::onLogLine(const QDBusMessage& message) {
  if (message.service() != tracker_->owner()) {
    return;
  }
  if (auto line = builds_wire::logLineFromArguments(message.arguments())) {
    emitLogLine(*line);
  }
}

void DBusBuildsClient::subscribe() {
  subscribed_owner_ = tracker_->owner();
  auto connection = tracker_->connection();
  connection.connect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("StateChanged"),
                     this, SLOT(onStateChanged(QDBusMessage)));
  connection.connect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("LogLine"), this,
                     SLOT(onLogLine(QDBusMessage)));
}

void DBusBuildsClient::unsubscribe() {
  if (subscribed_owner_.isEmpty()) {
    return;
  }
  auto connection = tracker_->connection();
  connection.disconnect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("StateChanged"),
                        this, SLOT(onStateChanged(QDBusMessage)));
  connection.disconnect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("LogLine"), this,
                        SLOT(onLogLine(QDBusMessage)));
  subscribed_owner_.clear();
}
