#include "holonight_packages_domain/build_ports.h"

namespace holonight_packages_domain {

DependencyOracle::~DependencyOracle() = default;
InstallStateSource::~InstallStateSource() = default;
BuiltPackageReader::~BuiltPackageReader() = default;
AurInfoPort::~AurInfoPort() = default;
BuildStore::~BuildStore() = default;
UserUnitManager::~UserUnitManager() = default;

BuildJournal::~BuildJournal() = default;

std::string buildJournalLine(const BuildJournalEntry& entry) {
  const auto orDash = [](std::string_view text) { return text.empty() ? std::string("-") : std::string(text); };
  return "build " + orDash(entry.build) + " pkgbase=" + orDash(entry.pkgbase) +
         " state=" + orDash(entry.state ? buildStateName(*entry.state) : std::string_view()) +
         " outcome=" + orDash(entry.outcome) + " reason=" + orDash(buildReasonName(entry.reason)) +
         (entry.batch.empty() ? std::string() : " batch=" + entry.batch);
}

}  // namespace holonight_packages_domain
