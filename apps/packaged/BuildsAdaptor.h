#pragma once

#include "BuildsIntrospection.h"
#include "BuildsProtocol.h"
#include "BuildsService.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QString>
#include <QStringList>

#include <functional>

// aur-build-workflow DESIGN 5.1, 5.5: org.holonight.Packages1.Builds over BuildsService. Every method uses a delayed
// reply sent from the service's completion, so the main thread never waits for the build thread (REQ-F-062). The
// introspection is the checked-in XML (REQ-F-065). StateChanged goes to all clients; LogLine only to the unique names
// that attached, and a client that leaves the bus is forgotten.
class BuildsAdaptor : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.holonight.Packages1.Builds")
  Q_CLASSINFO("D-Bus Introspection", HOLONIGHT_BUILDS_INTROSPECTION)
  Q_PROPERTY(uint ProtocolVersion READ protocolVersion)

 public:
  using ConnectionGetter = std::function<QDBusConnection()>;

  // `parent` is the exported object; `path` its object path, for the signals.
  BuildsAdaptor(QObject* parent, BuildsService* service, ConnectionGetter connection, QString path);

  // NOLINTNEXTLINE(readability-convert-member-functions-to-static): a Q_PROPERTY READ must be a member.
  [[nodiscard]] uint protocolVersion() const { return builds_wire::kProtocolVersion; }

  // The sinks that BuildsService sends its signals to.
  void sendStateChanged(const builds_wire::StateChangedData& change) const;
  void sendLogLine(const QString& client, const builds_wire::LogLineData& line) const;

 public slots:
  // The slot names are the D-Bus method names.
  // NOLINTBEGIN(readability-identifier-naming)
  void CheckToolchain(const QDBusMessage& message);
  void Plan(const QString& pkgname, const QString& intent, const QDBusMessage& message);
  void GetReviewPlan(const QString& build_id, const QDBusMessage& message);
  void GetReviewFiles(const QString& build_id, const QDBusMessage& message);
  void GetReviewText(const QString& build_id, uint file_index, const QString& view, const QDBusMessage& message);
  void Approve(const QString& build_id, const QString& commit, const QDBusMessage& message);
  void Start(const QString& build_id, const QDBusMessage& message);
  void Cancel(const QString& build_id, const QDBusMessage& message);
  void Attach(const QString& build_id, qulonglong after_seq, const QDBusMessage& message);
  void Detach(const QString& build_id, const QDBusMessage& message);
  void ListBuilds(const QDBusMessage& message);
  void GetArtifacts(const QString& build_id, const QDBusMessage& message);
  void BeginInstall(const QString& build_id, const QStringList& selected, const QDBusMessage& message);
  void EndInstall(const QString& build_id, const QString& outcome, const QDBusMessage& message);
  void Discard(const QString& build_id, const QDBusMessage& message);
  void GetCleanup(const QString& build_id, const QDBusMessage& message);
  void DismissCleanup(const QString& build_id, const QDBusMessage& message);
  // NOLINTEND(readability-identifier-naming)

 private:
  void reply(const QDBusMessage& message, const QVariantList& arguments) const;
  void refuse(const QDBusMessage& message, const QString& text) const;
  // Sends the reply for `refusal` when the arguments were malformed; true when the call goes on.
  [[nodiscard]] bool accepted(const QDBusMessage& message, const BuildsService::Refusal& refusal) const;

  BuildsService* service_;
  ConnectionGetter connection_;
  QString path_;
  QDBusServiceWatcher watcher_;
  QDBusServiceWatcher installer_watcher_;
};
