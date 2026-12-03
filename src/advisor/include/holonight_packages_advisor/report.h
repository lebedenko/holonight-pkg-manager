#pragma once

#include "holonight_packages_advisor/level.h"

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_advisor {

struct EvidenceRow {
  std::string label;
  std::string value;

  bool operator==(const EvidenceRow&) const = default;
};

// The structured part of an Arch News finding (arch-news-matching D-10): the card formats the date and offers the link.
struct NewsRef {
  std::string link;  // as stored; the view decides whether to offer it (REQ-F-037)
  std::chrono::sys_seconds published;
  std::vector<std::string> packages;  // the matched package names, in transaction order

  bool operator==(const NewsRef&) const = default;
};

struct Finding {
  std::string rule_id;  // "K1", "G1", "P3", ...: stable, for tests and logs
  Severity severity = Severity::Action;
  Level level = Level::None;  // None for an info finding
  std::string title;          // the engine prefixes "Expected: " or "Detected: "
  std::string explanation;
  std::vector<EvidenceRow> evidence;
  std::optional<NewsRef> news;  // set only by the Arch News rule
};

// Something the user may need to do; never raises the level (REQ-F-005).
struct Task {
  std::string kind;  // "pacnew" or "pacsave"
  std::string text;
  std::string copy_text;  // what the card's copy action puts on the clipboard
};

// What could not be inspected, and why (REQ-F-006).
struct CoverageNote {
  std::string source;  // "kernel", "modules", "processes", "systemd", "execution", "baseline", ...
  std::string text;

  bool operator==(const CoverageNote&) const = default;
};

struct AdvisorReport {
  Phase phase = Phase::Pre;
  Level overall = Level::None;
  std::string headline;
  std::vector<Finding> findings;  // level descending (info last), then rule order
  std::vector<Task> tasks;
  std::vector<CoverageNote> coverage;

  [[nodiscard]] bool partial() const noexcept { return !coverage.empty(); }
};

}  // namespace holonight_packages_advisor
