#pragma once

#include "holonight_packages_domain/file_descriptor.h"
#include "holonight_packages_domain/package.h"
#include "holonight_packages_domain/transaction_error.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_domain {

// InstallLocal (aur-build-workflow REQ-F-066) is appended so that the existing values stay.
enum class PlanAction : std::uint8_t { Install, Remove, Upgrade, InstallLocal };

// One option of PreparePlan as the helper received it: the key and, when the variant held a string, its value; when
// the variant held an a{ss}, its entries (install-provider-choice REQ-F-001).
struct PlanOption {
  std::string key;
  std::optional<std::string> value;
  std::optional<std::map<std::string, std::string>> map;

  bool operator==(const PlanOption&) const = default;
};

inline constexpr std::string_view kInstallReasonOption = "install_reason";
inline constexpr std::string_view kInstallReasonDependency = "dependency";
// install-provider-choice REQ-F-001, REQ-F-006 (c): subject (the dependency libalpm asks a provider for) to the chosen
// package, install only, at most 32 entries.
inline constexpr std::string_view kProvidersOption = "providers";
inline constexpr std::size_t kMaxProviderAnswers = 32;

// One locally built package file of PrepareLocalPlan: the identity that the caller expects (REQ-F-050) and, on the
// helper side, the staged copy. `staged` is set by the helper's stager, never from a caller's input.
struct LocalPackage {
  std::string name;
  std::string base;
  std::string version;  // epoch:pkgver-pkgrel, the epoch only when it is not zero
  std::string arch;
  std::string sha256;  // 64 lowercase hex characters
  std::filesystem::path staged;
  // The GUI side (aur-build-workflow DESIGN 5.7): a read-only descriptor of the built file, sent in place of a path.
  // Shared so that a request can be copied; equal when it is the same descriptor object.
  std::shared_ptr<const FileDescriptor> descriptor;

  bool operator==(const LocalPackage&) const = default;
};

// The local part of a plan request. `build` correlates the request with a build of holonight-packaged and appears in
// the journal; it is never treated as proof of approval (REQ-F-051).
struct LocalInstall {
  std::string build;
  std::vector<LocalPackage> packages;

  bool operator==(const LocalInstall&) const = default;
};

[[nodiscard]] std::string_view planActionName(PlanAction action) noexcept;

// What a caller may ask for: an action and package names. Nothing else (REQ-F-016, REQ-F-017).
struct PlanRequest {
  PlanAction action = PlanAction::Install;
  std::vector<std::string> names;
  // Explicit is the default and sends no option; Dependency is the PreparePlan option install_reason = "dependency"
  // (aur-build-workflow REQ-F-047). The enum is the one of package.h.
  InstallReason reason = InstallReason::Explicit;
  std::optional<LocalInstall> local;  // set exactly when action is InstallLocal; names then equal its package names
  // The provider answers of an install (install-provider-choice REQ-F-002): subject to chosen package. Ordered, so that
  // equality and the journal are deterministic. Kept with the plan, so Execute re-resolves with them (REQ-F-004).
  std::map<std::string, std::string> providers;

  bool operator==(const PlanRequest&) const = default;
};

inline constexpr std::size_t kMaxRequestNames = 64;
inline constexpr std::size_t kMaxPackageNameLength = 255;
inline constexpr std::size_t kMaxOffendingValueBytes = 256;
inline constexpr std::size_t kMaxLocalPackages = 16;
inline constexpr std::size_t kBuildIdLength = 32;

// REQ-F-013: characters from [a-z0-9@._+-], not beginning with '-' or '.', 1 to 255 characters.
[[nodiscard]] bool matchesPackageNameGrammar(std::string_view name) noexcept;

// REQ-F-013 and REQ-F-014: the grammar, and additionally no path separator, no ".pkg.tar" and no URL scheme, so a name
// can never be read as a file or a URL.
[[nodiscard]] bool isValidPackageName(std::string_view name) noexcept;

// An offending value as it may be echoed to the caller: at most 256 bytes, control characters replaced (REQ-F-014).
[[nodiscard]] std::string sanitizeOffendingValue(std::string_view value);

// Validates the options of PrepareUpgrade: the map must be empty (system-upgrade REQ-F-002). A failure is
// InvalidArgument naming the sanitized keys. Runs before libalpm is touched.
[[nodiscard]] std::expected<PlanRequest, TransactionFailure> validateUpgradeRequest(
    const std::vector<std::string>& optionKeys);

// Validates what a caller sent to PreparePlan before libalpm is touched: the action, 1 to 64 unique valid names, and
// the options (REQ-F-014..016). The options are `install_reason` with the string value "dependency", and only for
// install (aur-build-workflow REQ-F-047, REQ-C-002), and `providers`, an a{ss} of at most 32 entries whose keys and
// values are valid names, and only for install (install-provider-choice REQ-F-001, REQ-F-006 (a) to (d)). A failure is
// InvalidArgument whose `names` hold the sanitized offending values (names, or option keys).
[[nodiscard]] std::expected<PlanRequest, TransactionFailure> validateRequest(std::string_view action,
                                                                             const std::vector<std::string>& names,
                                                                             const std::vector<PlanOption>& options);

// Validates what a caller sent to PrepareLocalPlan before any file is read: a build id of 32 lowercase hex characters,
// 1 to 16 packages with valid unique names, a valid base, version, architecture and SHA-256, a selection equal to the
// set of package names, and no option (REQ-F-050, REQ-F-066). `staged` is cleared. A failure is InvalidArgument naming
// the sanitized offending values.
[[nodiscard]] std::expected<PlanRequest, TransactionFailure> validateLocalRequest(
    std::string_view build, std::vector<LocalPackage> packages, const std::vector<std::string>& selected,
    const std::vector<std::string>& optionKeys);

}  // namespace holonight_packages_domain
