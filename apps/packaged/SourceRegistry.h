#pragma once

#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_domain/external_source.h"

#include <QObject>

#include <memory>
#include <string_view>
#include <vector>

// external-sources-aur (DESIGN 5.6): the ordered sources of org.holonight.Packages1.Sources. Main thread. The built-in
// "repositories" entry comes first; it is searched in process by the application and has no search object here.
class SourceRegistry : public QObject {
  Q_OBJECT

 public:
  static constexpr std::string_view kRepositoriesId = "repositories";

  explicit SourceRegistry(QObject* parent = nullptr);

  // In registration order after "repositories". main.cpp adds the AurSource; tests add their fake.
  void add(std::shared_ptr<holonight_packages_application::RemotePackageSource> source);

  [[nodiscard]] static holonight_packages_domain::SourceDescriptor repositoriesDescriptor();
  [[nodiscard]] std::vector<holonight_packages_domain::SourceDescriptor> descriptors() const;
  // Null for "repositories" and for an unknown id.
  [[nodiscard]] std::shared_ptr<holonight_packages_application::RemotePackageSource> find(
      std::string_view source_id) const;

 public slots:
  // Emits sourcesChanged once when the list differs from the last one emitted (or the list at registration).
  void refresh();

 signals:
  void sourcesChanged(const std::vector<holonight_packages_domain::SourceDescriptor>& descriptors);

 private:
  std::vector<std::shared_ptr<holonight_packages_application::RemotePackageSource>> sources_;
  std::vector<holonight_packages_domain::SourceDescriptor> last_;
};
