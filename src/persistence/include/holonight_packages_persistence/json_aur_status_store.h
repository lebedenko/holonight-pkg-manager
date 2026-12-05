#pragma once

#include "holonight_packages_domain/aur_status_store.h"

#include <cstdint>
#include <filesystem>
#include <functional>

namespace holonight_packages_persistence {

struct JsonAurStatusStoreHooks {
  // Fault injection for tests: runs after the temporary file is complete and before the rename. Returning false
  // makes save() fail at that point.
  std::function<bool()> before_rename;
  std::function<bool()> enabled;
};

// external-sources-aur (DESIGN 4.2, D-7): aur-status.json, schema version 1. load() is read-only and treats the file as
// untrusted (size, entry count, schema and types); save() belongs to holonight-packaged and writes compact JSON with
// the entries sorted by name, the maintainer and error texts cut at their limits.
class JsonAurStatusStore final : public holonight_packages_domain::AurStatusStore {
 public:
  static constexpr int kSchemaVersion = 1;
  static constexpr std::uintmax_t kMaxFileBytes = 2ULL << 20U;
  static constexpr std::size_t kMaxLinkTemplates = 8;

  explicit JsonAurStatusStore(std::filesystem::path file, JsonAurStatusStoreHooks hooks = {});

  [[nodiscard]] const std::filesystem::path& file() const { return file_; }

  [[nodiscard]] std::expected<holonight_packages_domain::AurStatusLoad, holonight_packages_domain::AurStoreError> load()
      const override;
  [[nodiscard]] std::expected<void, holonight_packages_domain::AurStoreError> save(
      const holonight_packages_domain::AurStatus& status) override;

 private:
  std::filesystem::path file_;
  JsonAurStatusStoreHooks hooks_;
};

}  // namespace holonight_packages_persistence
