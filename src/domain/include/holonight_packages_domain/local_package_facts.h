#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace holonight_packages_domain {

// deterministic-advisor (DESIGN 4.2, D-8): what the local package database says about installed packages, for the
// advisor's rules. Read-only; the sync `.files` databases are never used (REQ-F-020).
enum class DependencyOp : std::uint8_t { None, Equal, GreaterEqual, LessEqual, Greater, Less };

struct LocalDependency {
  std::string name;
  DependencyOp op = DependencyOp::None;
  std::string version;

  bool operator==(const LocalDependency&) const = default;
};

struct LocalPackageFacts {
  std::string name;
  std::string version;
  std::vector<std::string> files;  // relative to the root, without a leading '/'; directories omitted
  std::vector<LocalDependency> depends;
  std::vector<std::string> provides;  // names only
  std::int64_t install_date = 0;      // Unix seconds (%INSTALLDATE%); 0 = unknown (arch-news-matching D-8)

  bool operator==(const LocalPackageFacts&) const = default;
};

struct LocalFactsError {
  std::string message;
};

struct LocalFactsResult {
  std::vector<LocalPackageFacts> packages;  // the installed members of the requested names, in request order
  // Installed packages outside the requested names with an exact '=' dependency on a member or on one of its provides
  // (the lock group of DESIGN 8.3: a change of nvidia-utils alone finds the module package that pins it).
  std::vector<LocalPackageFacts> pinners;
};

class LocalPackageFactsSource {
 public:
  LocalPackageFactsSource() = default;
  LocalPackageFactsSource(const LocalPackageFactsSource&) = default;
  LocalPackageFactsSource(LocalPackageFactsSource&&) = default;
  LocalPackageFactsSource& operator=(const LocalPackageFactsSource&) = default;
  LocalPackageFactsSource& operator=(LocalPackageFactsSource&&) = default;
  virtual ~LocalPackageFactsSource();

  // Blocking and read-only: for a worker thread. A name that is not installed is absent from the result. Every call
  // opens the database afresh, so a read after a transaction sees the new state.
  [[nodiscard]] virtual std::expected<LocalFactsResult, LocalFactsError> read(
      std::span<const std::string> names) const = 0;
};

}  // namespace holonight_packages_domain
