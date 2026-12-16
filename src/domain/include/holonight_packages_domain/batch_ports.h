#pragma once

#include "holonight_packages_domain/batch_types.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The ports of a batch update (aur-bulk-update DESIGN 4.1). The AUR status comes through the existing AurStatusStore.
namespace holonight_packages_domain {

// One JSON file per batch under the state directory (DESIGN 4.3).
class BatchStore {
 public:
  BatchStore() = default;
  BatchStore(const BatchStore&) = default;
  BatchStore(BatchStore&&) = default;
  BatchStore& operator=(const BatchStore&) = default;
  BatchStore& operator=(BatchStore&&) = default;
  virtual ~BatchStore();

  // Writes the record of `record.id`; the error is a text for the journal.
  [[nodiscard]] virtual std::expected<void, std::string> saveBatch(const BatchRecord& record) = 0;
  [[nodiscard]] virtual std::optional<BatchRecord> loadBatch(std::string_view batch) const = 0;
  // Every valid record, oldest creation first; an invalid file is skipped.
  [[nodiscard]] virtual std::vector<BatchRecord> loadBatches() const = 0;
  // Retention (DESIGN 4.3): the newest ended batches, every batch that has not ended, and every ended batch whose
  // cleanup offer is still open.
  virtual void prune() = 0;
};

// The checklist rows (REQ-F-002 to REQ-F-007).
class CandidateSource {
 public:
  CandidateSource() = default;
  CandidateSource(const CandidateSource&) = default;
  CandidateSource(CandidateSource&&) = default;
  CandidateSource& operator=(const CandidateSource&) = default;
  CandidateSource& operator=(CandidateSource&&) = default;
  virtual ~CandidateSource();

  [[nodiscard]] virtual std::vector<Candidate> candidates() const = 0;
};

}  // namespace holonight_packages_domain
