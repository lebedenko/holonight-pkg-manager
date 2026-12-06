#include "holonight_packages_application/local_package_stager.h"

#include <unistd.h>
#include <utility>

namespace holonight_packages_application {

OwnedDescriptor::OwnedDescriptor(OwnedDescriptor&& other) noexcept
    : descriptor_(std::exchange(other.descriptor_, -1)) {}

OwnedDescriptor& OwnedDescriptor::operator=(OwnedDescriptor&& other) noexcept {
  if (this != &other) {
    reset();
    descriptor_ = std::exchange(other.descriptor_, -1);
  }
  return *this;
}

OwnedDescriptor::~OwnedDescriptor() { reset(); }

void OwnedDescriptor::reset() noexcept {
  if (descriptor_ >= 0) {
    ::close(descriptor_);
    descriptor_ = -1;
  }
}

LocalPackageStager::~LocalPackageStager() = default;

}  // namespace holonight_packages_application
