#pragma once

#include "holonight_packages_domain/local_package_facts.h"

#include <filesystem>

namespace holonight_packages_backends {

// The libalpm implementation of LocalPackageFactsSource: a fresh handle on the local database per call, released
// before it returns. It never registers a sync database (deterministic-advisor REQ-F-020).
class AlpmLocalPackageFactsSource final : public holonight_packages_domain::LocalPackageFactsSource {
 public:
  AlpmLocalPackageFactsSource(std::filesystem::path root, std::filesystem::path database_path);

  [[nodiscard]] std::expected<holonight_packages_domain::LocalFactsResult, holonight_packages_domain::LocalFactsError>
  read(std::span<const std::string> names) const override;

 private:
  std::filesystem::path root_;
  std::filesystem::path database_path_;
};

}  // namespace holonight_packages_backends
