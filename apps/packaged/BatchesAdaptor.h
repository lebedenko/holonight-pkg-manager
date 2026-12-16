#pragma once

#include "BatchesIntrospection.h"
#include "BatchesProtocol.h"
#include "BatchesService.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QString>
#include <QStringList>

#include <functional>

// aur-bulk-update DESIGN 5.1: org.holonight.Packages1.Batches over BatchesService. Every method but Get, List and
// DismissCleanup answers from the service's completion, so the main thread never waits for the build thread. The
// introspection is the checked-in XML. BatchChanged goes to all clients, sent from the callback that persisted the
// change (REQ-NF-005). A client that began an install and leaves the bus ends it as unknown.
class BatchesAdaptor : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.holonight.Packages1.Batches")
  Q_CLASSINFO("D-Bus Introspection", HOLONIGHT_BATCHES_INTROSPECTION)
  Q_PROPERTY(uint ProtocolVersion READ protocolVersion)

 public:
  using ConnectionGetter = std::function<QDBusConnection()>;

  BatchesAdaptor(QObject* parent, BatchesService* service, ConnectionGetter connection, QString path);

  // NOLINTNEXTLINE(readability-convert-member-functions-to-static): a Q_PROPERTY READ must be a member.
  [[nodiscard]] uint protocolVersion() const { return batches_wire::kBatchesProtocolVersion; }

  void sendBatchChanged(const holonight_packages_domain::BatchSummary& batch) const;

 public slots:
  // NOLINTBEGIN(readability-identifier-naming)
  void ListCandidates(const QDBusMessage& message);
  void Begin(const QStringList& pkgbases, const QDBusMessage& message);
  void Plan(const QString& batch_id, const QDBusMessage& message);
  void Decide(const QString& batch_id, const QString& pkgbase, const QString& decision, const QString& commit,
              const QDBusMessage& message);
  void Continue(const QString& batch_id, const QDBusMessage& message);
  void StartBuilds(const QString& batch_id, const QDBusMessage& message);
  void End(const QString& batch_id, const QString& reason, const QDBusMessage& message);
  void Skip(const QString& batch_id, const QDBusMessage& message);
  void Cancel(const QString& batch_id, const QDBusMessage& message);
  void Get(const QString& batch_id, const QDBusMessage& message);
  void List(const QDBusMessage& message);
  void BeginInstall(const QString& batch_id, const QStringList& selected, const QDBusMessage& message);
  void EndInstall(const QString& batch_id, const QString& outcome, const QDBusMessage& message);
  void Discard(const QString& batch_id, const QDBusMessage& message);
  void GetCleanup(const QString& batch_id, const QDBusMessage& message);
  void DismissCleanup(const QString& batch_id, const QDBusMessage& message);
  // NOLINTEND(readability-identifier-naming)

 private:
  void reply(const QDBusMessage& message, const QVariantList& arguments) const;
  // Sends the InvalidArgument error for a malformed call; true when the call goes on.
  [[nodiscard]] bool accepted(const QDBusMessage& message, const BatchesService::Refusal& refusal) const;
  [[nodiscard]] std::function<void(holonight_packages_domain::BuildResult)> resultReply(
      const QDBusMessage& message) const;

  BatchesService* service_;
  ConnectionGetter connection_;
  QString path_;
  QDBusServiceWatcher installer_watcher_;
};
