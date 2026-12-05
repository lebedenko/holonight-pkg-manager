#include "SourceRegistry.h"

#include <string>
#include <utility>

using holonight_packages_application::RemotePackageSource;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceTrust;

SourceRegistry::SourceRegistry(QObject* parent) : QObject(parent), last_(descriptors()) {}

void SourceRegistry::add(std::shared_ptr<RemotePackageSource> source) {
  sources_.push_back(std::move(source));
  last_ = descriptors();
}

SourceDescriptor SourceRegistry::repositoriesDescriptor() {
  return {
      .id = std::string(kRepositoriesId),
      .label = "Repositories",
      .available = true,
      .unavailable_reason = {},
      .trust = SourceTrust::Distribution,
      .remote = false,
      .has_details = false,
      .can_install = false,
      .trust_notice = {},
      .updates_note = {},
      .install_note = {},
  };
}

std::vector<SourceDescriptor> SourceRegistry::descriptors() const {
  std::vector<SourceDescriptor> list{repositoriesDescriptor()};
  list.reserve(sources_.size() + 1);
  for (const auto& source : sources_) {
    list.push_back(source->descriptor());
  }
  return list;
}

std::shared_ptr<RemotePackageSource> SourceRegistry::find(std::string_view source_id) const {
  for (const auto& source : sources_) {
    if (source->descriptor().id == source_id) {
      return source;
    }
  }
  return nullptr;
}

void SourceRegistry::refresh() {
  auto current = descriptors();
  if (current == last_) {
    return;
  }
  last_ = std::move(current);
  emit sourcesChanged(last_);
}
