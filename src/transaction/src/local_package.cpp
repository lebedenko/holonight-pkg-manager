#include "local_package.h"

#include <cstdlib>
#include <string_view>
#include <utility>

namespace holonight_packages_transaction {
namespace {

using holonight_packages_domain::LocalPackage;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;

// A locally built package carries no repository signature. Its integrity comes from the staged digest, the identity
// check and the user's confirmation, never from a .sig file next to it; LocalFileSigLevel is not consulted.
constexpr int kLocalPackageSigLevel = 0;

TransactionFailure failure(TransactionErrorCode code, const LocalPackage& expected) {
  return TransactionFailure{.code = code, .names = {expected.name}, .choices = {}};
}

std::string_view text(const char* value) { return value != nullptr ? std::string_view(value) : std::string_view(); }

}  // namespace

std::optional<std::string> fileSha256(const std::filesystem::path& file) {
  char* digest = alpm_compute_sha256sum(file.c_str());
  if (digest == nullptr) {
    return std::nullopt;
  }
  std::string result(digest);
  std::free(digest);  // NOLINT(cppcoreguidelines-no-malloc): libalpm allocates the digest with malloc
  return result;
}

std::expected<LoadedLocalPackage, TransactionFailure> loadLocalPackage(alpm_handle_t* handle,
                                                                       const LocalPackage& expected) {
  if (handle == nullptr || expected.staged.empty()) {
    return std::unexpected(failure(TransactionErrorCode::PackageFileInvalid, expected));
  }
  const auto digest = fileSha256(expected.staged);
  if (!digest) {
    return std::unexpected(failure(TransactionErrorCode::PackageFileInvalid, expected));
  }
  if (*digest != expected.sha256) {
    return std::unexpected(failure(TransactionErrorCode::IdentityMismatch, expected));
  }
  alpm_pkg_t* raw = nullptr;
  const int status = alpm_pkg_load(handle, expected.staged.c_str(), 1, kLocalPackageSigLevel, &raw);
  LoadedLocalPackage package(raw);
  if (status != 0 || !package) {
    return std::unexpected(failure(TransactionErrorCode::PackageFileInvalid, expected));
  }
  const std::string_view name = text(alpm_pkg_get_name(package.get()));
  // makepkg always writes pkgbase; a package without one is its own base.
  const std::string_view base =
      alpm_pkg_get_base(package.get()) != nullptr ? text(alpm_pkg_get_base(package.get())) : name;
  const bool same = name == expected.name && base == expected.base &&
                    text(alpm_pkg_get_version(package.get())) == expected.version &&
                    text(alpm_pkg_get_arch(package.get())) == expected.arch;
  if (!same) {
    return std::unexpected(failure(TransactionErrorCode::IdentityMismatch, expected));
  }
  return package;
}

}  // namespace holonight_packages_transaction
