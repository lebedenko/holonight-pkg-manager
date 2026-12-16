#include "holonight_packages_domain/build_pipeline.h"

namespace holonight_packages_domain {

BuildPipelinePort::~BuildPipelinePort() = default;

BuildPipelinePort::ListenerId BuildPipelinePort::listen(Events events) {
  const ListenerId listener = ++next_listener_;
  listeners_.emplace_back(listener, std::move(events));
  return listener;
}

void BuildPipelinePort::unlisten(ListenerId listener) {
  std::erase_if(listeners_, [listener](const auto& entry) { return entry.first == listener; });
}

// A copy: a listener may unlisten (or a new one listen) while the event runs.
void BuildPipelinePort::emitStateChanged(const BuildStateChange& change) const {
  const auto listeners = listeners_;
  for (const auto& [listener, events] : listeners) {
    if (events.state_changed) {
      events.state_changed(change);
    }
  }
}

void BuildPipelinePort::emitLogLine(const BuildLogEvent& line) const {
  const auto listeners = listeners_;
  for (const auto& [listener, events] : listeners) {
    if (events.log_line) {
      events.log_line(line);
    }
  }
}

void BuildPipelinePort::emitAvailability(bool available) const {
  const auto listeners = listeners_;
  for (const auto& [listener, events] : listeners) {
    if (events.availability_changed) {
      events.availability_changed(available);
    }
  }
}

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
