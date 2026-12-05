#pragma once

#include "SourceRegistry.h"
#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_application/source_call_scheduler.h"
#include "holonight_packages_application/update_check_ports.h"

#include <QObject>
#include <QString>

#include <functional>
#include <memory>
#include <string>
#include <vector>

// external-sources-aur (DESIGN 5.6, 6.2): the logic of org.holonight.Packages1.Sources in plain C++, so it is testable
// without D-Bus. Main thread. A sink is invoked exactly once: at once for a refusal (no request is made), otherwise
// later from the source's completion or from the scheduler when a newer call supersedes this one (REQ-F-002).
class SourcesService : public QObject {
  Q_OBJECT

 public:
  using SearchSink = std::function<void(holonight_packages_application::SearchOutcome)>;
  using DetailsSink = std::function<void(holonight_packages_application::DetailsOutcome)>;

  SourcesService(SourceRegistry* registry, holonight_packages_application::SourceCallScheduler::TimerFactory make_timer,
                 QObject* parent = nullptr);
  ~SourcesService() override;
  SourcesService(const SourcesService&) = delete;
  SourcesService& operator=(const SourcesService&) = delete;
  SourcesService(SourcesService&&) = delete;
  SourcesService& operator=(SourcesService&&) = delete;

  [[nodiscard]] std::vector<holonight_packages_domain::SourceDescriptor> listSources() const;
  void search(const std::string& source, const QString& query, SearchSink sink);
  void details(const std::string& source, const std::string& record_id, DetailsSink sink);

 private:
  // The source to call, or the refusal. `details` adds the NoDetails check.
  struct Resolved {
    std::shared_ptr<holonight_packages_application::RemotePackageSource> source;
    holonight_packages_domain::SourceDescriptor descriptor;
  };
  [[nodiscard]] std::expected<Resolved, holonight_packages_domain::SourceError> resolve(
      const std::string& source_id) const;

  SourceRegistry* registry_;
  std::unique_ptr<holonight_packages_application::SourceCallScheduler> scheduler_;
};
