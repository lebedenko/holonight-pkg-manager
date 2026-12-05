// external-sources-aur REQ-F-005, REQ-F-007, REQ-F-036 (DESIGN 4.1): the generic record types and their one ordering.
#include "holonight_packages_domain/external_source.h"

#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace holonight_packages_domain {
namespace {

ExternalRecord record(std::string name, double rank, std::string key = {}) {
  ExternalRecord result;
  result.name = std::move(name);
  result.id = key.empty() ? result.name : std::move(key);
  result.rank = rank;
  return result;
}

std::vector<std::string> ids(const std::vector<ExternalRecord>& records) {
  std::vector<std::string> result;
  result.reserve(records.size());
  for (const ExternalRecord& entry : records) {
    result.push_back(entry.id);
  }
  return result;
}

TEST(ExternalSourceTest, SortOrdersByRankDescendingThenNameThenId) {
  std::vector<ExternalRecord> records{
      record("beta", 1.0),       record("alpha", 1.0), record("zeta", 7.5),
      record("alpha", 1.0, "b"), record("low", 0.0),   record("alpha", 1.0, "a"),
  };
  sortRecordsByRank(records);
  EXPECT_EQ(ids(records), (std::vector<std::string>{"zeta", "a", "alpha", "b", "beta", "low"}));
}

TEST(ExternalSourceTest, RecordDefaultsAreAvailableCommunityAndUnmarked) {
  const ExternalRecord fresh;
  EXPECT_EQ(fresh.status, RecordStatus::Available);
  EXPECT_EQ(fresh.trust, SourceTrust::Community);
  EXPECT_FALSE(fresh.out_of_date);
  EXPECT_FALSE(fresh.orphan);
  EXPECT_FALSE(fresh.installed);
  EXPECT_TRUE(fresh.links.empty());
}

TEST(ExternalSourceTest, ADescriptorCannotInstallAndIsLocalByDefault) {
  const SourceDescriptor descriptor;
  EXPECT_TRUE(descriptor.available);
  EXPECT_FALSE(descriptor.remote);
  EXPECT_FALSE(descriptor.can_install);
  EXPECT_EQ(descriptor.trust, SourceTrust::Distribution);
}

}  // namespace
}  // namespace holonight_packages_domain
