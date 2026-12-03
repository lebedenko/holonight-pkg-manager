#include "holonight_packages_platform/host_facts_collector.h"

#include <set>
#include <utility>

namespace holonight_packages_platform {
namespace {

namespace advisor = holonight_packages_advisor;
namespace domain = holonight_packages_domain;

advisor::DependencyOp operatorOf(domain::DependencyOp kind) {
  switch (kind) {
    case domain::DependencyOp::None:
      return advisor::DependencyOp::None;
    case domain::DependencyOp::Equal:
      return advisor::DependencyOp::Equal;
    case domain::DependencyOp::GreaterEqual:
      return advisor::DependencyOp::GreaterEqual;
    case domain::DependencyOp::LessEqual:
      return advisor::DependencyOp::LessEqual;
    case domain::DependencyOp::Greater:
      return advisor::DependencyOp::Greater;
    case domain::DependencyOp::Less:
      return advisor::DependencyOp::Less;
  }
  return advisor::DependencyOp::None;
}

advisor::PackageFacts toAdvisor(domain::LocalPackageFacts facts) {
  advisor::PackageFacts package{
      .name = std::move(facts.name),
      .version = std::move(facts.version),
      .files = std::move(facts.files),
      .depends = {},
      .provides = std::move(facts.provides),
      .dkms_trees = {},
      .install_date = facts.install_date,
  };
  for (auto& dependency : facts.depends) {
    package.depends.push_back({
        .name = std::move(dependency.name),
        .op = operatorOf(dependency.op),
        .version = std::move(dependency.version),
    });
  }
  return package;
}

// The local database entries of the changed packages and of the installed packages that pin one of them. Before
// the transaction and at the baseline they are the old lists; after it, the new ones (REQ-F-020, DESIGN D-12).
class LocalPackagesCollector final : public FactCollector {
 public:
  explicit LocalPackagesCollector(std::shared_ptr<const domain::LocalPackageFactsSource> source)
      : source_(std::move(source)) {}

  [[nodiscard]] std::string_view id() const noexcept override { return "packages"; }
  [[nodiscard]] bool wanted(CollectPurpose /*purpose*/) const noexcept override { return true; }

  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& context) override {
    if (!source_) {
      return std::unexpected(CollectorError{.message = "The package database is not available."});
    }
    std::vector<std::string> names;
    std::set<std::string> seen;
    for (const auto& change : context.changes) {
      if (seen.insert(change.name).second) {
        names.push_back(change.name);
      }
    }
    auto read = source_->read(names);
    if (!read) {
      return std::unexpected(CollectorError{.message = "The package database could not be read."});
    }
    for (auto& facts : read->packages) {
      context.host->packages.push_back(toAdvisor(std::move(facts)));
    }
    for (auto& facts : read->pinners) {
      context.host->packages.push_back(toAdvisor(std::move(facts)));
    }
    return {};
  }

 private:
  std::shared_ptr<const domain::LocalPackageFactsSource> source_;
};

}  // namespace

std::unique_ptr<FactCollector> makeLocalPackagesCollector(
    std::shared_ptr<const domain::LocalPackageFactsSource> packages) {
  return std::make_unique<LocalPackagesCollector>(std::move(packages));
}

}  // namespace holonight_packages_platform
