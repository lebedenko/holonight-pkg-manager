#pragma once

#include <filesystem>

namespace holonight_packages_platform {

// Where the collectors read the system (deterministic-advisor REQ-C-004). There are no defaults: the composition root
// passes /proc, /sys, /usr/lib/modules and /usr/src, and tests pass fixture trees under a temporary directory.
struct FactRoots {
  std::filesystem::path proc;
  std::filesystem::path sys;
  std::filesystem::path modules;
  std::filesystem::path src;
};

}  // namespace holonight_packages_platform
