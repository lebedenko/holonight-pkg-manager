#pragma once

#include "holonight_packages_advisor/host_facts.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_advisor {

struct ShippedUnit {
  std::string name;  // "sshd.service", or "getty@.service" for a template
  Scope scope = Scope::System;

  [[nodiscard]] bool isTemplate() const noexcept { return name.contains("@."); }
  // The pattern a manager is asked with: a template "x@.service" becomes "x@*.service".
  [[nodiscard]] std::string pattern() const;
  // Whether a unit name the manager reported is this unit or an instance of this template.
  [[nodiscard]] bool matches(std::string_view unit) const;

  bool operator==(const ShippedUnit&) const = default;
};

[[nodiscard]] bool isLiteralServiceUnit(std::string_view unit);

// The .service units a package's file list ships under usr/lib/systemd/{system,user} (DESIGN D-14). Pure.
[[nodiscard]] std::vector<ShippedUnit> shippedUnits(std::span<const std::string> files);

}  // namespace holonight_packages_advisor
