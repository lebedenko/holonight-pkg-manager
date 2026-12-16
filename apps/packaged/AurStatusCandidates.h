#pragma once

#include "holonight_packages_domain/aur_status_store.h"
#include "holonight_packages_domain/batch_ports.h"
#include "holonight_packages_domain/build_ports.h"

#include <memory>
#include <vector>

// aur-bulk-update DESIGN 5.3: the checklist rows of a batch from aur-status.json (the Phase 4a classification), the
// local database (pkgbases and installed outputs) and the build store (a ready or installing build of a pkgbase
// disables its row). Runs on the build thread; it only reads.
class AurStatusCandidates final : public holonight_packages_domain::CandidateSource {
 public:
  AurStatusCandidates(std::shared_ptr<const holonight_packages_domain::AurStatusStore> status,
                      std::shared_ptr<const holonight_packages_domain::InstallStateSource> installed,
                      std::shared_ptr<const holonight_packages_domain::BuildStore> builds);

  [[nodiscard]] std::vector<holonight_packages_domain::Candidate> candidates() const override;

 private:
  std::shared_ptr<const holonight_packages_domain::AurStatusStore> status_;
  std::shared_ptr<const holonight_packages_domain::InstallStateSource> installed_;
  std::shared_ptr<const holonight_packages_domain::BuildStore> builds_;
};
