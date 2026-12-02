#include "holonight_packages_advisor/unit_files.h"

namespace holonight_packages_advisor {
namespace {

constexpr std::string_view kSystemUnits = "usr/lib/systemd/system/";
constexpr std::string_view kUserUnits = "usr/lib/systemd/user/";
constexpr std::string_view kService = ".service";

}  // namespace

std::string ShippedUnit::pattern() const {
  if (!isTemplate()) {
    return name;
  }
  std::string text = name;
  text.insert(text.find('@') + 1, "*");
  return text;
}

bool ShippedUnit::matches(std::string_view unit) const {
  if (!isTemplate()) {
    return unit == name;
  }
  const std::string_view prefix = std::string_view(name).substr(0, name.find('@') + 1);
  return unit.starts_with(prefix) && unit.ends_with(kService) && unit.size() > prefix.size() + kService.size();
}

std::vector<ShippedUnit> shippedUnits(std::span<const std::string> files) {
  std::vector<ShippedUnit> units;
  for (const std::string& file : files) {
    const std::string_view path(file);
    Scope scope = Scope::System;
    std::string_view rest;
    if (path.starts_with(kSystemUnits)) {
      rest = path.substr(kSystemUnits.size());
    } else if (path.starts_with(kUserUnits)) {
      rest = path.substr(kUserUnits.size());
      scope = Scope::User;
    } else {
      continue;
    }
    // Only units directly in the directory; drop-ins and wants links live in subdirectories (DESIGN D-14).
    if (rest.contains('/') || !rest.ends_with(kService) || rest.size() == kService.size()) {
      continue;
    }
    units.push_back(ShippedUnit{.name = std::string(rest), .scope = scope});
  }
  return units;
}

}  // namespace holonight_packages_advisor
