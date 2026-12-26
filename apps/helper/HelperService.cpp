#include "HelperService.h"

#include "HelperAdaptor.h"
#include "HelperIdentity.h"
#include "WireTypes.h"

#include <QDBusArgument>
#include <QMap>
#include <QMetaObject>

#include <fcntl.h>
#include <map>
#include <optional>
#include <string>

namespace holonight_helper {
namespace {

// A string variant keeps its value and an a{ss} its entries; any other type keeps only the key, which validation then
// refuses.
// An a{ss} inside the variant of an a{sv} arrives as a QDBusArgument; anything else is not a map
// (install-provider-choice REQ-F-006 (b)).
std::optional<std::map<std::string, std::string>> stringMapOf(const QVariant& value) {
  if (value.typeId() != qMetaTypeId<QDBusArgument>()) {
    return std::nullopt;
  }
  const auto argument = value.value<QDBusArgument>();
  if (argument.currentSignature() != QLatin1String("a{ss}")) {
    return std::nullopt;
  }
  QMap<QString, QString> entries;
  argument >> entries;
  std::map<std::string, std::string> result;
  for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
    result.emplace(it.key().toStdString(), it.value().toStdString());
  }
  return result;
}

std::vector<holonight_packages_domain::PlanOption> toPlanOptions(const QVariantMap& options) {
  std::vector<holonight_packages_domain::PlanOption> result;
  result.reserve(static_cast<std::size_t>(options.size()));
  for (auto it = options.cbegin(); it != options.cend(); ++it) {
    holonight_packages_domain::PlanOption option{.key = it.key().toStdString(), .value = std::nullopt, .map = {}};
    if (it.value().typeId() == QMetaType::QString) {
      option.value = it.value().toString().toStdString();
    }
    option.map = stringMapOf(it.value());
    result.push_back(std::move(option));
  }
  return result;
}

std::vector<std::string> toStd(const QStringList& values) {
  std::vector<std::string> result;
  for (const QString& value : values) {
    result.push_back(value.toStdString());
  }
  return result;
}

}  // namespace

HelperService::HelperService(QDBusConnection connection, holonight_packages_application::PlanService& plans,
                             QObject* parent)
    : QObject(parent), connection_(std::move(connection)), plans_(&plans), adaptor_(new HelperAdaptor(this)) {
  helper_wire::registerHelperWireTypes();
  // Called on the worker thread; the signal itself is sent from this object's thread.
  plans_->setProgressForward([this](const std::string& owner, const std::string& planId,
                                    const holonight_packages_domain::ProgressUpdate& update) {
    QMetaObject::invokeMethod(
        this,
        [this, owner = QString::fromStdString(owner), planId = QString::fromStdString(planId),
         phase = QString::fromUtf8(holonight_packages_domain::progressPhaseName(update.phase).data()),
         current = update.current, total = update.total,
         item = QString::fromStdString(update.item)] { sendProgress(owner, planId, phase, current, total, item); },
        Qt::QueuedConnection);
  });
}

HelperService::~HelperService() = default;

bool HelperService::start() {
  return connection_.registerObject(QString::fromLatin1(kObjectPath), this, QDBusConnection::ExportAdaptors) &&
         connection_.registerService(QString::fromLatin1(kBusName));
}

bool HelperService::busy() const { return plans_->slotBusy(); }

void HelperService::reply(const QDBusMessage& message, const QVariantList& values) {
  connection_.send(message.createReply(values));
}

void HelperService::watch(const QString& unique_name) {
  if (watchers_.contains(unique_name)) {
    return;
  }
  auto* watcher = new QDBusServiceWatcher(unique_name, connection_, QDBusServiceWatcher::WatchForUnregistration, this);
  watchers_.insert(unique_name, watcher);
  connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this, unique_name](const QString&) {
    if (auto* gone = watchers_.take(unique_name)) {
      gone->deleteLater();
    }
    plans_->callerGone(unique_name.toStdString());
  });
}

void HelperService::preparePlan(const QDBusMessage& message, const QString& action, const QStringList& names,
                                const QVariantMap& options) {
  const QString caller = message.service();
  plans_->prepare(
      caller.toStdString(), action.toStdString(), toStd(names), toPlanOptions(options),
      [this, message, caller](std::expected<holonight_packages_application::PlanService::Prepared,
                                            holonight_packages_domain::TransactionFailure>
                                  result) {
        if (!result) {
          reply(message, {QVariant::fromValue(toWire(result.error())), QString(), QVariant::fromValue(PreviewWire{})});
          return;
        }
        watch(caller);
        reply(message, {
                           QVariant::fromValue(okStatus()),
                           QString::fromStdString(result->id),
                           QVariant::fromValue(toWire(result->plan, result->expires_at)),
                       });
      });
}

void HelperService::prepareUpgrade(const QDBusMessage& message, const QVariantMap& options) {
  const QString caller = message.service();
  // Watched from the start: a disconnect during the preparation is a cancel (system-upgrade REQ-F-035).
  watch(caller);
  plans_->prepareUpgrade(caller.toStdString(), toStd(options.keys()),
                         [this, message](std::expected<holonight_packages_application::PlanService::Prepared,
                                                       holonight_packages_domain::TransactionFailure>
                                             result) {
                           if (!result) {
                             reply(message, {
                                                QVariant::fromValue(toWire(result.error())),
                                                QString(),
                                                QVariant::fromValue(UpgradePreviewWire{}),
                                            });
                             return;
                           }
                           reply(message, {
                                              QVariant::fromValue(okStatus()),
                                              QString::fromStdString(result->id),
                                              QVariant::fromValue(toUpgradeWire(result->plan, result->expires_at)),
                                          });
                         });
}

void HelperService::prepareLocalPlan(const QDBusMessage& message, const QString& buildId,
                                     const QList<helper_wire::LocalFileWire>& files, const QStringList& selected,
                                     const QVariantMap& options) {
  const QString caller = message.service();
  std::vector<holonight_packages_domain::LocalPackage> packages;
  std::vector<holonight_packages_application::OwnedDescriptor> descriptors;
  packages.reserve(static_cast<std::size_t>(files.size()));
  descriptors.reserve(static_cast<std::size_t>(files.size()));
  for (const helper_wire::LocalFileWire& file : files) {
    packages.push_back(holonight_packages_domain::LocalPackage{
        .name = file.name.toStdString(),
        .base = file.base.toStdString(),
        .version = file.version.toStdString(),
        .arch = file.arch.toStdString(),
        .sha256 = file.sha256.toStdString(),
        .staged = {},
    });
    // An invalid descriptor stays -1 and is refused by the stager as PackageFileInvalid.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): fcntl(2) is variadic.
    const int own = file.descriptor.isValid() ? ::fcntl(file.descriptor.fileDescriptor(), F_DUPFD_CLOEXEC, 0) : -1;
    descriptors.emplace_back(own);
  }
  watch(caller);
  plans_->prepareLocal(
      caller.toStdString(), buildId.toStdString(), std::move(packages), std::move(descriptors), toStd(selected),
      toStd(options.keys()),
      [this, message](std::expected<holonight_packages_application::PlanService::Prepared,
                                    holonight_packages_domain::TransactionFailure>
                          result) {
        if (!result) {
          reply(message, {QVariant::fromValue(toWire(result.error())), QString(), QVariant::fromValue(PreviewWire{})});
          return;
        }
        reply(message, {
                           QVariant::fromValue(okStatus()),
                           QString::fromStdString(result->id),
                           QVariant::fromValue(toWire(result->plan, result->expires_at)),
                       });
      });
}

void HelperService::execute(const QDBusMessage& message, const QString& planId) {
  plans_->execute(message.service().toStdString(), planId.toStdString(),
                  [this, message, planId](const holonight_packages_domain::ExecutionResult& result) {
                    if (journal_) {
                      std::string line = "plan " + planId.toStdString() + " ended: " +
                                         std::string(holonight_packages_domain::executionOutcomeName(result.outcome));
                      if (result.outcome == holonight_packages_domain::ExecutionOutcome::Failed) {
                        line += " " + std::string(holonight_packages_domain::transactionErrorName(result.failure.code));
                      }
                      // Counts only: the facts' names and paths stay out of the helper's journal (REQ-F-033).
                      line += " (" + std::to_string(result.facts.pacnew.size()) + " pacnew, " +
                              std::to_string(result.facts.pacsave.size()) + " pacsave, " +
                              std::to_string(result.facts.failed_hooks.size() + result.facts.failed_scriptlets.size()) +
                              " failed hooks or scripts)";
                      journal_(holonight_packages_transaction::LogLevel::Info, line);
                    }
                    if (sendsExecutionFacts(result)) {
                      sendExecutionFacts(message.service(), toFactsWire(result.facts, planId));
                    }
                    reply(message, {QVariant::fromValue(toWire(result))});
                  });
}

void HelperService::cancel(const QDBusMessage& message, const QString& planId) {
  const auto result = plans_->cancel(message.service().toStdString(), planId.toStdString());
  reply(message, {QVariant::fromValue(result ? okStatus() : toWire(result.error()))});
}

void HelperService::planTotals(const QDBusMessage& message, const QString& planId) {
  const auto result = plans_->planTotals(message.service().toStdString(), planId.toStdString());
  const QVariantList arguments{
      QVariant::fromValue(result ? okStatus() : toWire(result.error())),
      QVariant::fromValue(qulonglong{result ? result->download_bytes : 0}),
      QVariant::fromValue(qlonglong{result ? result->installed_size_change : 0}),
  };
  reply(message, arguments);
}

void HelperService::sendExecutionFacts(const QString& owner, const helper_wire::ExecutionFactsWire& facts) {
  // Targeted like Progress, and sent before the reply on the same connection, so the bus delivers it first
  // (deterministic-advisor DESIGN 6).
  QDBusMessage signal = QDBusMessage::createTargetedSignal(
      owner, QString::fromLatin1(kObjectPath), QString::fromLatin1(kInterfaceName), QStringLiteral("ExecutionFacts"));
  signal.setArguments(helper_wire::executionFactsArguments(facts));
  connection_.send(signal);
}

void HelperService::sendProgress(const QString& owner, const QString& planId, const QString& phase, uint current,
                                 uint total, const QString& item) {
  // A targeted signal: only the owner's unique name receives it (REQ-F-050).
  QDBusMessage signal = QDBusMessage::createTargetedSignal(
      owner, QString::fromLatin1(kObjectPath), QString::fromLatin1(kInterfaceName), QStringLiteral("Progress"));
  signal << planId << phase << current << total << item;
  connection_.send(signal);
}

}  // namespace holonight_helper
