#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <string>

// aur-build-workflow DESIGN 5.5, REQ-F-064: one journal line per build request outcome and state change, through
// qInfo (the user service sends it to the journal). The line holds ids, names and codes only.
// aur-bulk-update REQ-NF-003: one line per batch event ("batch <id> pkgbase=... state=... outcome=... reason=...").
void writeBatchJournalLine(const std::string& line);

class QtBuildJournal final : public holonight_packages_domain::BuildJournal {
 public:
  void write(const holonight_packages_domain::BuildJournalEntry& entry) override;
};
