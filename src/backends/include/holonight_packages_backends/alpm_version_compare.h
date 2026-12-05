#pragma once

#include <string_view>

namespace holonight_packages_backends {

// external-sources-aur (DESIGN D-3): pacman's version ordering (epoch, pkgver, pkgrel) for the AUR classification,
// injected into the domain as holonight_packages_domain::VersionCompare. Returns <0, 0 or >0 as pacman does.
[[nodiscard]] int alpmVersionCompare(std::string_view left, std::string_view right);

}  // namespace holonight_packages_backends
