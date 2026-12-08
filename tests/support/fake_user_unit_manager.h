#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <set>
#include <string>
#include <vector>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1: records stop() and exists(); a unit exists while its name is in `running`.
class FakeUserUnitManager final : public holonight_packages_domain::UserUnitManager {
 public:
  bool stop(std::string_view unit) override {
    stops.emplace_back(unit);
    if (!stop_works) {
      return false;
    }
    running.erase(std::string(unit));
    return true;
  }
  [[nodiscard]] bool exists(std::string_view unit) const override {
    asked.emplace_back(unit);
    return running.contains(std::string(unit));
  }

  std::set<std::string> running;
  std::vector<std::string> stops;
  mutable std::vector<std::string> asked;
  bool stop_works = true;
};

}  // namespace holonight_packages_testing
