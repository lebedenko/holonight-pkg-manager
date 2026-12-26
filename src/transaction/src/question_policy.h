#pragma once

#include "holonight_packages_domain/transaction_error.h"

#include <alpm.h>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_transaction {

// Answers libalpm questions without ever blocking or asking a caller (REQ-F-053, REQ-F-054). It records what libalpm
// wanted decided so the resolver and the executor can report it:
//   provider with a caller's answer -> answered with the index of the chosen candidate (install-provider-choice
//                                      REQ-F-002); an answer that is not a candidate is recorded as a decision
//   provider / replace / conflict   -> answered "no / first", recorded as a NeedsDecision choice (identical
//                                      choices once: libalpm may ask the same question again in one prepare)
//   skip unresolvable packages      -> answered "no", recorded
//   install an ignored package      -> answered "no", recorded
//   corrupted package               -> answered per setCorruptedAnswer(), recorded
//   import a key                    -> always "no"
// In upgrade mode (system-upgrade REQ-F-020, REQ-F-030) a replacement is accepted, as pacman's default answer is,
// and recorded as a replacement instead of a decision. Everything else is answered as above.
class QuestionPolicy {
 public:
  void handle(alpm_question_t* question);

  void setUpgradeMode(bool upgrade) { upgradeMode_ = upgrade; }

  // The caller's provider answers, subject to chosen package (install-provider-choice REQ-F-002). Resets the record of
  // which answers were applied.
  void setProviderAnswers(const std::map<std::string, std::string>& answers);
  // The subjects whose answer broke a rule, sorted: an answer whose subject was asked but whose chosen package was
  // never among the candidates (REQ-F-006 (e)), and an answer whose subject was never asked (REQ-F-006 (f)). Only
  // meaningful after a complete dependency resolution.
  [[nodiscard]] std::vector<std::string> providerAnswerViolations() const;
  // The answers that selected a candidate, subject to chosen package (journal only).
  [[nodiscard]] std::map<std::string, std::string> appliedProviderAnswers() const;
  [[nodiscard]] const auto& providerCandidates() const { return providerCandidates_; }
  // Replacements accepted in upgrade mode: (installed package, replacing package).
  [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& acceptedReplacements() const {
    return replacements_;
  }

  // Whether the next corrupted-package question deletes the cached file (so a retry downloads it again).
  void setCorruptedAnswer(bool remove) { corruptedRemove_ = remove; }

  void clear();

  [[nodiscard]] const std::vector<holonight_packages_domain::NeedsDecisionChoice>& decisions() const {
    return decisions_;
  }
  [[nodiscard]] const std::vector<std::string>& unresolvable() const { return unresolvable_; }
  [[nodiscard]] const std::vector<std::string>& ignoredTargets() const { return ignored_; }
  [[nodiscard]] const std::vector<std::string>& corruptedFiles() const { return corrupted_; }
  [[nodiscard]] alpm_errno_t lastCorruptedReason() const { return corruptedReason_; }
  [[nodiscard]] bool keyImportRefused() const { return keyImportRefused_; }
  // One entry per question, the question type only (no libalpm text).
  [[nodiscard]] const std::vector<std::string>& askedTypes() const { return asked_; }

 private:
  std::vector<holonight_packages_domain::NeedsDecisionChoice> decisions_;
  std::vector<std::string> unresolvable_;
  std::vector<std::string> ignored_;
  std::vector<std::string> corrupted_;
  std::vector<std::string> asked_;
  alpm_errno_t corruptedReason_ = static_cast<alpm_errno_t>(0);
  bool corruptedRemove_ = true;
  bool keyImportRefused_ = false;
  bool upgradeMode_ = false;
  std::vector<std::pair<std::string, std::string>> replacements_;
  std::map<std::string, std::string> providerAnswers_;
  std::map<std::string, std::set<std::string>> providerCandidates_;

  void recordDecision(holonight_packages_domain::NeedsDecisionChoice choice);
};

}  // namespace holonight_packages_transaction
