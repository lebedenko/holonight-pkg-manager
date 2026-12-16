#pragma once

#include "holonight_packages_domain/batch_ports.h"

#include <vector>

namespace holonight_packages_testing {

// aur-bulk-update DESIGN 10: the checklist rows as the test sets them.
class FakeCandidateSource final : public holonight_packages_domain::CandidateSource {
 public:
  [[nodiscard]] std::vector<holonight_packages_domain::Candidate> candidates() const override { return rows; }

  std::vector<holonight_packages_domain::Candidate> rows;
};

}  // namespace holonight_packages_testing
