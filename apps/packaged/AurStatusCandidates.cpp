#include "AurStatusCandidates.h"

#include "holonight_packages_build/batch_rules.h"

#include <set>
#include <string>
#include <utility>

using holonight_packages_domain::BuildState;

AurStatusCandidates::AurStatusCandidates(std::shared_ptr<const holonight_packages_domain::AurStatusStore> status,
                                         std::shared_ptr<const holonight_packages_domain::InstallStateSource> installed,
                                         std::shared_ptr<const holonight_packages_domain::BuildStore> builds)
    : status_(std::move(status)), installed_(std::move(installed)), builds_(std::move(builds)) {}

std::vector<holonight_packages_domain::Candidate> AurStatusCandidates::candidates() const {
  const auto loaded = status_->load();
  if (!loaded || !loaded->status) {
    return {};  // no classification yet: nothing to offer (REQ-F-001)
  }
  std::set<std::string> waiting;
  for (const auto& record : builds_->loadBuilds()) {
    if (record.state == BuildState::Ready || record.state == BuildState::Installing) {
      waiting.insert(record.pkgbase);
    }
  }
  return holonight_packages_build::buildCandidates(
      *loaded->status, [this](std::string_view pkgbase) { return installed_->installedOfBase(pkgbase); }, waiting);
}
