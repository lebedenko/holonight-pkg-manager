#pragma once

#include "holonight_packages_domain/build_types.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The single table from a build reason to its display text (aur-build-workflow DESIGN 8). The service sends the code
// and this text; the GUI shows the text it receives.
namespace holonight_packages_build {

struct ReasonArguments {
  std::string name;                // %n: a package or property name
  std::string repository;          // %r
  std::vector<std::string> names;  // %list, joined with ", "
  std::string detail;              // %detail
};

// Every AUR-supplied value is sanitized (plain text, at most 256 bytes each) before it is put into the text.
// DESIGN 5.5 step 4: a makepkg log line that names why a build failed: the no-space error gives DiskSpace (REQ-F-032)
// and a failed source download gives SourceDownloadFailed (REQ-F-017). nullopt for every other line.
[[nodiscard]] std::optional<holonight_packages_domain::BuildReason> failureLineReason(std::string_view line);

[[nodiscard]] std::string buildReasonText(holonight_packages_domain::BuildReason reason,
                                          const ReasonArguments& arguments = {});

}  // namespace holonight_packages_build
