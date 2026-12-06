#pragma once

#include "holonight_packages_domain/transaction_error.h"
#include "holonight_packages_domain/transaction_request.h"

#include <alpm.h>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace holonight_packages_transaction {

// Frees a loaded package file that no transaction took over.
struct LocalPackageDeleter {
  void operator()(alpm_pkg_t* package) const noexcept { alpm_pkg_free(package); }
};
using LoadedLocalPackage = std::unique_ptr<alpm_pkg_t, LocalPackageDeleter>;

// The SHA-256 of a file as 64 lowercase hex characters, computed by libalpm; nullopt when it cannot be read.
[[nodiscard]] std::optional<std::string> fileSha256(const std::filesystem::path& file);

// Loads the staged copy `expected.staged` of a locally built package with no signature check (the only place that
// sets that level, rule B-006) and compares it with the identity that the caller expected (local-package design
// REQ-F-050). An unreadable or invalid archive is PackageFileInvalid; a different SHA-256, name, base, full version
// or architecture is IdentityMismatch. Both name the expected package.
[[nodiscard]] std::expected<LoadedLocalPackage, holonight_packages_domain::TransactionFailure> loadLocalPackage(
    alpm_handle_t* handle, const holonight_packages_domain::LocalPackage& expected);

}  // namespace holonight_packages_transaction
