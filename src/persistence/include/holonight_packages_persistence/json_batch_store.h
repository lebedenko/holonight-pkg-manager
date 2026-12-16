#pragma once

#include "holonight_packages_domain/batch_ports.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace holonight_packages_persistence {

// aur-bulk-update DESIGN 4.3 and 4.4: the limits of the batch records. The defaults are the production values.
struct BatchStoreLimits {
  std::size_t batches_kept = 10;  // ended batches whose cleanup offer is closed
  std::size_t members_max = 16;
  std::uint64_t record_file_max = std::uint64_t{64} * 1024;
};

// One record per batch in the state directory: <state>/batches/<id>.json. The directory is 0700 and each file 0600;
// every write is atomic. A file that is too large, of a wrong type, with a bad id, too many members or an unknown
// state is skipped and reported to `journal`. Not thread-safe: the build engine thread owns it.
class JsonBatchStore final : public holonight_packages_domain::BatchStore {
 public:
  using Journal = std::function<void(const std::string& line)>;

  explicit JsonBatchStore(std::filesystem::path state_dir, BatchStoreLimits limits = {}, Journal journal = {});

  [[nodiscard]] std::expected<void, std::string> saveBatch(
      const holonight_packages_domain::BatchRecord& record) override;
  [[nodiscard]] std::optional<holonight_packages_domain::BatchRecord> loadBatch(std::string_view batch) const override;
  [[nodiscard]] std::vector<holonight_packages_domain::BatchRecord> loadBatches() const override;
  void prune() override;

  // Fault injection for tests: runs before each rename; false fails that write.
  void setBeforeRename(std::function<bool()> hook) { before_rename_ = std::move(hook); }

 private:
  [[nodiscard]] std::filesystem::path batchesDir() const { return state_dir_ / "batches"; }
  [[nodiscard]] std::optional<holonight_packages_domain::BatchRecord> read(const std::filesystem::path& file) const;

  std::filesystem::path state_dir_;
  BatchStoreLimits limits_;
  Journal journal_;
  std::function<bool()> before_rename_;
};

}  // namespace holonight_packages_persistence
