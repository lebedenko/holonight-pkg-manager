#include "holonight_packages_domain/build_pipeline.h"

namespace holonight_packages_domain {

BuildPipelinePort::~BuildPipelinePort() = default;

std::string_view installOutcomeName(InstallOutcome outcome) noexcept {
  switch (outcome) {
    case InstallOutcome::Installed:
      return "installed";
    case InstallOutcome::NotAuthorized:
      return "not_authorized";
    case InstallOutcome::Busy:
      return "busy";
    case InstallOutcome::Refused:
      return "refused";
    case InstallOutcome::Failed:
      return "failed";
    case InstallOutcome::Unknown:
      return "unknown";
  }
  return "unknown";
}

}  // namespace holonight_packages_domain
