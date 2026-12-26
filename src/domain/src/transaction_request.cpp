#include "holonight_packages_domain/transaction_request.h"

#include <algorithm>
#include <set>
#include <utility>

namespace holonight_packages_domain {
namespace {

bool isGrammarCharacter(char character) noexcept {
  return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '@' ||
         character == '.' || character == '_' || character == '+' || character == '-';
}

bool isLowerHex(std::string_view text, std::size_t length) noexcept {
  return text.size() == length && std::ranges::all_of(text, [](char symbol) {
           return (symbol >= '0' && symbol <= '9') || (symbol >= 'a' && symbol <= 'f');
         });
}

// epoch:pkgver-pkgrel as libalpm writes it: no whitespace, no path separator, exactly one '-' before pkgrel.
bool isValidVersion(std::string_view version) noexcept {
  if (version.empty() || version.size() > kMaxPackageNameLength || version.front() == '-' || version.front() == '.') {
    return false;
  }
  const bool characters = std::ranges::all_of(version, [](char symbol) {
    return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') || (symbol >= '0' && symbol <= '9') ||
           symbol == '.' || symbol == '_' || symbol == '+' || symbol == ':' || symbol == '-' || symbol == '~';
  });
  const auto dash = version.rfind('-');
  return characters && dash != std::string_view::npos && dash > 0 && dash + 1 < version.size() &&
         std::ranges::count(version, '-') == 1;
}

bool isValidArch(std::string_view arch) noexcept {
  return !arch.empty() && arch.size() <= 32 && std::ranges::all_of(arch, [](char symbol) {
    return (symbol >= 'a' && symbol <= 'z') || (symbol >= '0' && symbol <= '9') || symbol == '_';
  });
}

// install-provider-choice REQ-F-006 (c), (d): at most 32 entries, and every key and value a valid name.
void appendProviderRefusals(const std::map<std::string, std::string>& providers, std::vector<std::string>& refusals) {
  if (providers.size() > kMaxProviderAnswers) {
    refusals.emplace_back(kProvidersOption);
    return;
  }
  for (const auto& [subject, chosen] : providers) {
    if (!isValidPackageName(subject)) {
      refusals.push_back(sanitizeOffendingValue(subject));
    } else if (!isValidPackageName(chosen)) {
      refusals.push_back(sanitizeOffendingValue(chosen));
    }
  }
}

TransactionFailure invalid(std::vector<std::string> offending) {
  return TransactionFailure{
      .code = TransactionErrorCode::InvalidArgument,
      .names = std::move(offending),
      .choices = {},
  };
}

}  // namespace

std::string_view planActionName(PlanAction action) noexcept {
  switch (action) {
    case PlanAction::Install:
      return "install";
    case PlanAction::Remove:
      return "remove";
    case PlanAction::Upgrade:
      return "upgrade";
    case PlanAction::InstallLocal:
      return "install_local";
  }
  return "install";
}

bool matchesPackageNameGrammar(std::string_view name) noexcept {
  if (name.empty() || name.size() > kMaxPackageNameLength || name.front() == '-' || name.front() == '.') {
    return false;
  }
  return std::ranges::all_of(name, isGrammarCharacter);
}

bool isValidPackageName(std::string_view name) noexcept {
  return matchesPackageNameGrammar(name) && !name.contains('/') && !name.contains(".pkg.tar") && !name.contains("://");
}

std::string sanitizeOffendingValue(std::string_view value) {
  std::string result;
  result.reserve(std::min(value.size(), kMaxOffendingValueBytes));
  for (const char character : value) {
    if (result.size() >= kMaxOffendingValueBytes) {
      break;
    }
    const bool control = static_cast<unsigned char>(character) < 0x20 || character == 0x7F;
    result.push_back(control ? '?' : character);
  }
  return result;
}

std::expected<PlanRequest, TransactionFailure> validateUpgradeRequest(const std::vector<std::string>& optionKeys) {
  if (!optionKeys.empty()) {
    std::vector<std::string> keys;
    keys.reserve(optionKeys.size());
    for (const std::string& key : optionKeys) {
      keys.push_back(sanitizeOffendingValue(key));
    }
    return std::unexpected(invalid(std::move(keys)));
  }
  return PlanRequest{.action = PlanAction::Upgrade, .names = {}};
}

std::expected<PlanRequest, TransactionFailure> validateRequest(std::string_view action,
                                                               const std::vector<std::string>& names,
                                                               const std::vector<PlanOption>& options) {
  PlanRequest request;
  if (action == "install") {
    request.action = PlanAction::Install;
  } else if (action == "remove") {
    request.action = PlanAction::Remove;
  } else {
    return std::unexpected(invalid({sanitizeOffendingValue(action)}));
  }
  std::vector<std::string> badOptions;
  bool providersSeen = false;
  for (const PlanOption& option : options) {
    const bool reason = option.key == kInstallReasonOption && request.action == PlanAction::Install &&
                        option.value == kInstallReasonDependency && request.reason == InstallReason::Explicit;
    if (reason) {
      request.reason = InstallReason::Dependency;
      continue;
    }
    if (option.key == kProvidersOption && request.action == PlanAction::Install && option.map && !providersSeen) {
      providersSeen = true;
      appendProviderRefusals(*option.map, badOptions);
      request.providers = *option.map;
      continue;
    }
    badOptions.push_back(sanitizeOffendingValue(option.key));
  }
  if (!badOptions.empty()) {
    return std::unexpected(invalid(std::move(badOptions)));
  }
  if (names.empty() || names.size() > kMaxRequestNames) {
    return std::unexpected(invalid({}));
  }
  std::vector<std::string> offending;
  std::set<std::string_view> seen;
  for (const std::string& name : names) {
    if (!isValidPackageName(name) || !seen.insert(name).second) {
      offending.push_back(sanitizeOffendingValue(name));
    }
  }
  if (!offending.empty()) {
    return std::unexpected(invalid(std::move(offending)));
  }
  request.names = names;
  return request;
}

std::expected<PlanRequest, TransactionFailure> validateLocalRequest(std::string_view build,
                                                                    std::vector<LocalPackage> packages,
                                                                    const std::vector<std::string>& selected,
                                                                    const std::vector<std::string>& optionKeys) {
  if (!optionKeys.empty()) {
    std::vector<std::string> keys;
    keys.reserve(optionKeys.size());
    for (const std::string& key : optionKeys) {
      keys.push_back(sanitizeOffendingValue(key));
    }
    return std::unexpected(invalid(std::move(keys)));
  }
  if (!isLowerHex(build, kBuildIdLength)) {
    return std::unexpected(invalid({sanitizeOffendingValue(build)}));
  }
  if (packages.empty() || packages.size() > kMaxLocalPackages) {
    return std::unexpected(invalid({}));
  }
  std::vector<std::string> offending;
  std::set<std::string> seen;
  for (LocalPackage& package : packages) {
    package.staged.clear();
    const bool valid = isValidPackageName(package.name) && isValidPackageName(package.base) &&
                       isValidVersion(package.version) && isValidArch(package.arch) && isLowerHex(package.sha256, 64);
    const bool fresh = seen.insert(package.name).second;
    if (!valid || !fresh) {
      offending.push_back(sanitizeOffendingValue(package.name));
    }
  }
  const std::set<std::string> chosen(selected.begin(), selected.end());
  if (chosen.size() != selected.size() || chosen != seen) {
    for (const std::string& name : selected) {
      if (!seen.contains(name)) {
        offending.push_back(sanitizeOffendingValue(name));
      }
    }
    if (offending.empty()) {
      offending.emplace_back("selected");
    }
  }
  if (!offending.empty()) {
    return std::unexpected(invalid(std::move(offending)));
  }
  PlanRequest request;
  request.action = PlanAction::InstallLocal;
  request.names.reserve(packages.size());
  for (const LocalPackage& package : packages) {
    request.names.push_back(package.name);
  }
  request.local = LocalInstall{.build = std::string(build), .packages = std::move(packages)};
  return request;
}

}  // namespace holonight_packages_domain
