#pragma once

#include "holonight_packages_domain/aur_status.h"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

namespace holonight_packages_domain {

// external-sources-aur (DESIGN 4.1, 4.2): the port over aur-status.json. holonight-packaged is the only writer; the GUI
// holds a const store and only loads.
enum class AurFileState : std::uint8_t { Absent, Valid, Invalid };  // Invalid: unreadable, oversized or malformed

struct AurStatusLoad {
  std::optional<AurStatus> status;  // set if and only if state is Valid
  AurFileState state = AurFileState::Absent;
};

struct AurStoreError {
  std::string message;  // developer-facing; logged only
};

class AurStatusStore {
 public:
  AurStatusStore() = default;
  AurStatusStore(const AurStatusStore&) = default;
  AurStatusStore(AurStatusStore&&) = default;
  AurStatusStore& operator=(const AurStatusStore&) = default;
  AurStatusStore& operator=(AurStatusStore&&) = default;
  virtual ~AurStatusStore();

  // READ-ONLY, safe in any process. An I/O error on an existing file is an error; an invalid file is a state.
  [[nodiscard]] virtual std::expected<AurStatusLoad, AurStoreError> load() const = 0;
  // WRITER ONLY. Atomic: on failure the previous file is intact (REQ-F-020).
  [[nodiscard]] virtual std::expected<void, AurStoreError> save(const AurStatus& status) = 0;
};

}  // namespace holonight_packages_domain
