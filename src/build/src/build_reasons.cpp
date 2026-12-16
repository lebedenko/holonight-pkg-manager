#include "holonight_packages_build/build_reasons.h"

#include "holonight_packages_build/log_buffer.h"

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;

constexpr std::size_t kMaxArgumentBytes = 256;

std::string clean(std::string_view value) {
  std::string text = sanitizeLogLine(value.substr(0, kMaxArgumentBytes));
  return text;
}

std::string quoted(const std::string& name) { return "\"" + clean(name) + "\""; }

std::string joined(const std::vector<std::string>& names) {
  std::string text;
  for (const std::string& name : names) {
    if (!text.empty()) {
      text += ", ";
    }
    text += clean(name);
  }
  return text;
}

}  // namespace

std::optional<BuildReason> failureLineReason(std::string_view line) {
  // Fixed substrings of makepkg, curl and the C library; the line is the unit's own output, so only these exact
  // phrases count.
  if (line.contains("No space left on device")) {
    return BuildReason::DiskSpace;
  }
  if (line.contains("Failure while downloading")) {
    return BuildReason::SourceDownloadFailed;
  }
  return std::nullopt;
}

std::string buildReasonText(BuildReason reason, const ReasonArguments& arguments) {
  switch (reason) {
    case BuildReason::None:
      return {};
    case BuildReason::AurDisabled:
      return "AUR is disabled";
    case BuildReason::BuildUnavailable:
      return "Building is not available: the build service needs a cache and a state directory";
    case BuildReason::InvalidName:
      return quoted(arguments.name) + " is not a valid package name";
    case BuildReason::NotFound:
      return "Not found in the AUR, or removed";
    case BuildReason::InRepository:
      return quoted(arguments.name) + " is in an official repository (" + clean(arguments.repository) +
             "), so it is not an AUR package";
    case BuildReason::AlreadyInstalled:
      return quoted(arguments.name) + " is already installed. Use Update.";
    case BuildReason::NotForeign:
      return quoted(arguments.name) + " is not an installed AUR package";
    case BuildReason::ToolchainMissing:
      return "Building AUR packages needs: " + joined(arguments.names);
    case BuildReason::BadSrcinfo:
      return "Missing or invalid .SRCINFO";
    case BuildReason::ArchUnsupported:
      return "Architecture not supported by this package";
    case BuildReason::UnsatisfiedDependencies:
      return "These dependencies are not in the official repositories and are not installed: " +
             joined(arguments.names);
    case BuildReason::ReviewTooLarge:
      return "The recipe is too large to review (more than 1 000 files or 256 MiB)";
    case BuildReason::Busy:
      return "Another build is running";
    case BuildReason::ArtifactWaiting:
      return "A built package is waiting to be installed or discarded";
    case BuildReason::ArtifactStoreFull:
      return "Artifact store is full";
    case BuildReason::DiskSpace:
      return "Not enough disk space for the build";
    case BuildReason::SandboxUnavailable:
      return "The build sandbox is not available: " + clean(arguments.detail);
    case BuildReason::SandboxPropertyRejected:
      return "The build sandbox cannot be applied: " + clean(arguments.name) + " was rejected";
    case BuildReason::SandboxNamespacesUnavailable:
      return "The build sandbox cannot be applied: user namespaces are not available";
    case BuildReason::SandboxLimitsUnverifiable:
      return "The build sandbox cannot be applied: the resource limits cannot be verified";
    case BuildReason::NoApproval:
      return "The commit has not been approved";
    case BuildReason::CommitMismatch:
      return "The commit differs from the one that was reviewed";
    case BuildReason::WorktreeMismatch:
      return "The work tree does not match the approved commit";
    case BuildReason::DependenciesMissing:
      return "Dependencies are still missing: " + joined(arguments.names);
    case BuildReason::CloneFailed:
      return "Cloning the repository failed";
    case BuildReason::SourceDownloadFailed:
      return "The source download failed";
    case BuildReason::BuildFailed:
      return "The build failed";
    case BuildReason::TimedOut:
      return "Timed out";
    case BuildReason::LogTooLarge:
      return "Build log too large";
    case BuildReason::PackageInvalid:
      return "The built package does not match the reviewed recipe";
    case BuildReason::ServiceRestarted:
      return "Service restarted during the build";
    case BuildReason::InstallOutcomeUnknown:
      return "The installation outcome is unknown. The built packages are kept.";
    case BuildReason::Discarded:
      return "The built package was discarded";
    case BuildReason::Expired:
      return "The built package expired after 7 days";
    case BuildReason::WrongState:
      return "Not allowed in this state";
    case BuildReason::UnknownBuild:
      return "Unknown build";
    case BuildReason::NotText:
      return "This file is not text";
    // The batch texts that the SPEC quotes are verbatim and lower case: the GUI shows them after a label.
    case BuildReason::BatchRunning:
      return "a batch update is running";
    case BuildReason::BatchMember:
      return "This build belongs to a batch update";
    case BuildReason::BatchTooLarge:
      return "A batch holds at most 16 packages and 16 package files";
    case BuildReason::NotCandidate:
      return quoted(arguments.name) + " is not an installed AUR package with an update";
    case BuildReason::BatchDependency:
      return "needs " + clean(arguments.detail) + ", which this batch is updating; update " + joined(arguments.names) +
             " first, then " + clean(arguments.name);
    case BuildReason::NoInstalledOutput:
      return "None of the installed packages of " + quoted(arguments.name) + " is built by its recipe any more";
    case BuildReason::SkippedByUser:
      return "skipped by the user";
    case BuildReason::BatchCancelled:
      return "batch cancelled";
    case BuildReason::DroppedByUser:
      return "dropped by the user";
    case BuildReason::ReviewTimedOut:
      return "review timed out";
    case BuildReason::ToolchainDeclined:
    case BuildReason::ToolchainFailed:
      return "The toolchain was not installed";
    case BuildReason::DependenciesDeclined:
    case BuildReason::DependenciesFailed:
      return "The build dependencies were not installed";
    case BuildReason::NoApprovedMembers:
      return "No package was approved";
    case BuildReason::NothingToDo:
      return "No package can be updated";
    case BuildReason::NothingBuilt:
      return "No package was built";
    case BuildReason::UndecidedMembers:
      return "Every package needs a decision first";
    case BuildReason::Installed:
      return "The packages were installed";
    case BuildReason::Cancelled:
      return "Cancelled";
  }
  return {};
}

}  // namespace holonight_packages_build
