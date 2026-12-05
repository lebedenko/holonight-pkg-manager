#include "holonight_packages_backends/alpm_version_compare.h"

#include <alpm.h>
#include <string>
#include <string_view>

namespace holonight_packages_backends {

int alpmVersionCompare(std::string_view left, std::string_view right) {
  // alpm_pkg_vercmp needs NUL-terminated strings; a string_view need not be one.
  const std::string left_text(left);
  const std::string right_text(right);
  return alpm_pkg_vercmp(left_text.c_str(), right_text.c_str());
}

}  // namespace holonight_packages_backends
