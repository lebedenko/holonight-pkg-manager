#pragma once

#include "SourcesIntrospection.h"
#include "SourcesProtocol.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QList>
#include <QString>

#include <functional>

class SourceRegistry;
class SourcesService;

// external-sources-aur (DESIGN 5.1, 5.6): org.holonight.Packages1.Sources over SourcesService. Search and Details use
// delayed replies and return at once, so the main thread never waits for a source (REQ-F-002). The introspection is
// the checked-in XML, because Qt cannot derive the out arguments of a delayed-reply slot (REQ-C-004).
class SourcesAdaptor : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.holonight.Packages1.Sources")
  Q_CLASSINFO("D-Bus Introspection", HOLONIGHT_SOURCES_INTROSPECTION)
  Q_PROPERTY(uint ProtocolVersion READ protocolVersion)

 public:
  using ConnectionGetter = std::function<QDBusConnection()>;

  // `parent` is the exported object (UpdateStatusService in holonight-packaged); `connection` returns the connection
  // that carries the delayed replies.
  SourcesAdaptor(QObject* parent, SourcesService* service, SourceRegistry* registry, ConnectionGetter connection);

  // NOLINTNEXTLINE(readability-convert-member-functions-to-static): a Q_PROPERTY READ must be a member.
  [[nodiscard]] uint protocolVersion() const { return sources_wire::kProtocolVersion; }

 public slots:
  // The slot names are the D-Bus method names.
  // NOLINTBEGIN(readability-identifier-naming)
  QList<sources_wire::SourceDescriptorWire> ListSources();
  void Search(const QString& source, const QString& query, const QDBusMessage& message);
  void Details(const QString& source, const QString& record_id, const QDBusMessage& message);
  // NOLINTEND(readability-identifier-naming)

 signals:
  // NOLINTNEXTLINE(readability-identifier-naming): the signal name is the D-Bus signal name.
  void SourcesChanged(const QList<sources_wire::SourceDescriptorWire>& sources);

 private:
  SourcesService* service_;
  ConnectionGetter connection_;
};
