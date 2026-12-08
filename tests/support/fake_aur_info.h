#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <QTimer>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1: an AurInfoPort answered from a map, on the event loop (never inline).
class FakeAurInfo final : public holonight_packages_domain::AurInfoPort {
 public:
  void lookup(std::vector<std::string> names, Done done) override {
    requests.push_back(names);
    std::expected<std::vector<Record>, std::string> answer;
    if (error) {
      answer = std::unexpected(*error);
    } else {
      std::vector<Record> found;
      for (const std::string& name : names) {
        if (const auto record = records.find(name); record != records.end()) {
          found.push_back(record->second);
        }
      }
      answer = std::move(found);
    }
    QTimer::singleShot(0, [done = std::move(done), answer = std::move(answer)] { done(answer); });
  }

  // A package whose pkgbase is `base` (its own name when empty).
  void add(const std::string& name, const std::string& base = {}, const std::string& version = "1.0-1") {
    records[name] = Record{.name = name, .package_base = base.empty() ? name : base, .version = version};
  }

  std::map<std::string, Record> records;
  std::optional<std::string> error;
  std::vector<std::vector<std::string>> requests;
};

}  // namespace holonight_packages_testing
