#pragma once

#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_domain/external_source.h"

#include <QObject>
#include <QString>

#include <vector>

// external-sources-aur (DESIGN 5.7): the GUI's view of org.holonight.Packages1.Sources. The GUI never opens a socket;
// every remote record arrives through this port (REQ-F-001). Tests use a fake.
class SourcesClient : public QObject {
  Q_OBJECT

 public:
  using QObject::QObject;

  // The service's list; empty while no compatible service answers (REQ-C-005).
  [[nodiscard]] virtual std::vector<holonight_packages_domain::SourceDescriptor> descriptors() const = 0;
  // The Explore page was opened: when no service owns the name, one ListSources may start it (REQ-F-053).
  virtual void activate() = 0;
  // Both return a token that the matching finished signal carries.
  virtual quint64 search(const QString& source, const QString& query) = 0;
  virtual quint64 details(const QString& source, const QString& record_id) = 0;

 signals:
  void descriptorsChanged();
  void searchFinished(quint64 token, const holonight_packages_application::SearchOutcome& outcome);
  void detailsFinished(quint64 token, const holonight_packages_application::DetailsOutcome& outcome);
};
