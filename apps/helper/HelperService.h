#pragma once

#include "HelperProtocol.h"
#include "holonight_packages_application/plan_service.h"
#include "holonight_packages_transaction/log_sink.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantMap>

class QDBusServiceWatcher;

namespace holonight_helper {

class HelperAdaptor;

// Glue between the system bus and PlanService (DESIGN 4, 5): takes the calls of the adaptor, answers them with delayed
// replies, sends Progress only to the plan owner, and watches each owner so a disconnect becomes a cancel. It holds no
// package logic of its own.
class HelperService : public QObject {
  Q_OBJECT

 public:
  HelperService(QDBusConnection connection, holonight_packages_application::PlanService& plans,
                QObject* parent = nullptr);
  ~HelperService() override;
  HelperService(const HelperService&) = delete;
  HelperService& operator=(const HelperService&) = delete;
  HelperService(HelperService&&) = delete;
  HelperService& operator=(HelperService&&) = delete;

  // Claims the well-known name and exports the object. False when the name is taken or the export fails.
  [[nodiscard]] bool start();

  [[nodiscard]] bool busy() const;

  // Where every Execute outcome is recorded (plan ID, outcome, code), also when its owner has gone (system-upgrade
  // REQ-F-059). Production passes the journal.
  void setJournal(holonight_packages_transaction::LogSink journal) { journal_ = std::move(journal); }

  // Called by the adaptor. PreparePlan and Execute answer later through `message`; Cancel answers at once.
  void preparePlan(const QDBusMessage& message, const QString& action, const QStringList& names,
                   const QVariantMap& options);
  void prepareUpgrade(const QDBusMessage& message, const QVariantMap& options);
  // Takes its own duplicate of every descriptor; the message's copies close with the message.
  void prepareLocalPlan(const QDBusMessage& message, const QString& buildId,
                        const QList<helper_wire::LocalFileWire>& files, const QStringList& selected,
                        const QVariantMap& options);
  void execute(const QDBusMessage& message, const QString& planId);
  void cancel(const QDBusMessage& message, const QString& planId);
  // GetPlanTotals (install-provider-choice REQ-F-008..010, REQ-F-027): answers at once, owner only.
  void planTotals(const QDBusMessage& message, const QString& planId);

 private:
  void watch(const QString& unique_name);
  void sendExecutionFacts(const QString& owner, const helper_wire::ExecutionFactsWire& facts);
  void sendProgress(const QString& owner, const QString& planId, const QString& phase, uint current, uint total,
                    const QString& item);
  void reply(const QDBusMessage& message, const QVariantList& values);

  QDBusConnection connection_;
  holonight_packages_application::PlanService* plans_;
  HelperAdaptor* adaptor_;
  QHash<QString, QDBusServiceWatcher*> watchers_;
  holonight_packages_transaction::LogSink journal_;
};

}  // namespace holonight_helper
