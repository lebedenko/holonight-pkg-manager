#pragma once

// external-sources-aur (DESIGN 11.1): doubles and JSON builders shared by the AUR tests. No live network (REQ-C-007).
#include "holonight_packages_domain/aur_status_store.h"
#include "holonight_packages_domain/foreign_package_source.h"

#include <QByteArray>

#include <atomic>
#include <expected>
#include <string>
#include <utility>
#include <vector>

namespace holonight_aur_testing {

class FakeForeignSource final : public holonight_packages_domain::ForeignPackageSource {
 public:
  explicit FakeForeignSource(std::vector<holonight_packages_domain::ForeignPackage> packages = {})
      : packages_(std::move(packages)) {}

  void set(std::vector<holonight_packages_domain::ForeignPackage> packages) { packages_ = std::move(packages); }
  void fail(std::string message) { failure_ = std::move(message); }
  [[nodiscard]] int calls() const { return calls_; }

  [[nodiscard]] std::expected<std::vector<holonight_packages_domain::ForeignPackage>,
                              holonight_packages_domain::ForeignSourceError>
  listForeign() const override {
    ++calls_;
    if (!failure_.empty()) {
      return std::unexpected(holonight_packages_domain::ForeignSourceError{.message = failure_});
    }
    return packages_;
  }

 private:
  std::vector<holonight_packages_domain::ForeignPackage> packages_;
  std::string failure_;
  mutable std::atomic<int> calls_{0};
};

// One RPC record with the required fields; `extra` is appended JSON (starting with a comma).
inline QByteArray aurRecord(const std::string& name, const std::string& version, const std::string& extra = {}) {
  return QByteArray::fromStdString(R"({"Name":")" + name + R"(","Version":")" + version + R"(")" + extra + "}");
}

inline QByteArray multiinfoOf(const std::vector<QByteArray>& records) {
  QByteArray body =
      R"({"version":5,"type":"multiinfo","resultcount":)" + QByteArray::number(records.size()) + R"(,"results":[)";
  for (std::size_t index = 0; index < records.size(); ++index) {
    body += (index == 0 ? QByteArray() : QByteArray(",")) + records[index];
  }
  return body + "]}";
}

}  // namespace holonight_aur_testing
