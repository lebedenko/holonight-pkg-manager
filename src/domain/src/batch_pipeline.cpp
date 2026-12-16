#include "holonight_packages_domain/batch_pipeline.h"

namespace holonight_packages_domain {

BatchPipelinePort::~BatchPipelinePort() = default;

std::string_view memberDecisionName(MemberDecision decision) noexcept {
  return decision == MemberDecision::Approve ? "approve" : "drop";
}

std::string_view batchEndReasonName(BatchEndReason reason) noexcept {
  switch (reason) {
    case BatchEndReason::ToolchainDeclined:
      return "toolchain_declined";
    case BatchEndReason::ToolchainFailed:
      return "toolchain_failed";
    case BatchEndReason::DependenciesDeclined:
      return "dependencies_declined";
    case BatchEndReason::DependenciesFailed:
      return "dependencies_failed";
  }
  return "toolchain_failed";
}

std::string_view batchInstallEndName(BatchInstallEnd end) noexcept {
  switch (end) {
    case BatchInstallEnd::Installed:
      return "installed";
    case BatchInstallEnd::Refused:
      return "refused";
    case BatchInstallEnd::Busy:
      return "busy";
    case BatchInstallEnd::Dismissed:
      return "dismissed";
    case BatchInstallEnd::NotAuthorized:
      return "not_authorized";
    case BatchInstallEnd::Failed:
      return "failed";
    case BatchInstallEnd::Unknown:
      return "unknown";
  }
  return "unknown";
}

}  // namespace holonight_packages_domain
