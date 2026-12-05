#include "holonight_packages_domain/external_source.h"

#include <algorithm>
#include <tuple>

namespace holonight_packages_domain {

void sortRecordsByRank(std::vector<ExternalRecord>& records) {
  std::ranges::stable_sort(records, [](const ExternalRecord& left, const ExternalRecord& right) {
    if (left.rank != right.rank) {
      return left.rank > right.rank;
    }
    return std::tie(left.name, left.id) < std::tie(right.name, right.id);
  });
}

}  // namespace holonight_packages_domain
