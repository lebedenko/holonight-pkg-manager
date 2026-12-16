// aur-bulk-update T-040 (REQ-F-002 to REQ-F-006, REQ-F-045): the batch checklist counts checked pkgbases and the
// package files they rebuild, never a size, and stops a batch above the request limit.
#include "BatchChecklistModel.h"

#include <QSignalSpy>

#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using holonight_packages_domain::BuildReason;
using holonight_packages_domain::CandidateSummary;

CandidateSummary candidate(const std::string& pkgbase, std::vector<std::string> pkgnames = {}, bool disabled = false) {
  if (pkgnames.empty()) {
    pkgnames = {pkgbase};
  }
  return {
      .candidate =
          {
              .pkgbase = pkgbase,
              .pkgnames = std::move(pkgnames),
              .installed_version = "1.0-1",
              .aur_version = "1.1-1",
              .disabled = disabled,
              .reason = disabled ? BuildReason::ArtifactWaiting : BuildReason::None,
          },
      .reason_text = disabled ? "A built package of " + pkgbase + " waits for installation" : "",
  };
}

std::vector<CandidateSummary> singles(int count) {
  std::vector<CandidateSummary> rows;
  rows.reserve(count);
  for (int index = 0; index < count; ++index) {
    rows.push_back(candidate("pkg" + std::to_string(index)));
  }
  return rows;
}

// REQ-F-003, REQ-F-006: every enabled row starts checked; a waiting-artifact row is disabled and never counted.
TEST(BatchChecklistModelTest, AllRowsAreCheckedAndTheCountFollows) {
  BatchChecklistModel model;
  QSignalSpy checked(&model, &BatchChecklistModel::checkedChanged);
  model.setCandidates({candidate("one"), candidate("two"), candidate("waiting", {}, true)});
  ASSERT_EQ(model.count(), 3);
  EXPECT_EQ(model.checkedCount(), 2);
  EXPECT_TRUE(model.data(model.index(0), BatchChecklistModel::CheckedRole).toBool());
  EXPECT_FALSE(model.data(model.index(2), BatchChecklistModel::CheckedRole).toBool());
  EXPECT_FALSE(model.data(model.index(2), BatchChecklistModel::EligibleRole).toBool());
  EXPECT_FALSE(model.data(model.index(2), BatchChecklistModel::ReasonTextRole).toString().isEmpty());

  model.setChecked(2, true);  // a disabled row cannot be checked
  EXPECT_EQ(model.checkedCount(), 2);
  model.setChecked(0, false);
  EXPECT_EQ(model.checkedCount(), 1);
  EXPECT_EQ(model.checkedPkgbases(), QStringList{QStringLiteral("two")});
  model.setChecked(0, true);
  EXPECT_EQ(model.checkedPkgbases(), (QStringList{QStringLiteral("one"), QStringLiteral("two")}));
  EXPECT_EQ(checked.count(), 3);
}

// REQ-F-004: the counts are pkgbases and files; no role carries a size.
TEST(BatchChecklistModelTest, TwoPkgbasesAndThreeFilesAreCounted) {
  BatchChecklistModel model;
  model.setCandidates({candidate("one", {"one", "one-libs"}), candidate("two")});
  EXPECT_EQ(model.checkedCount(), 2);
  EXPECT_EQ(model.fileCount(), 3);
  EXPECT_EQ(model.data(model.index(0), BatchChecklistModel::PkgnamesRole).toStringList().size(), 2);
  for (const QByteArray& role : model.roleNames()) {
    EXPECT_FALSE(role.toLower().contains("size")) << role.toStdString();
    EXPECT_FALSE(role.toLower().contains("byte")) << role.toStdString();
  }
}

// REQ-F-045: above 16 files or 16 pkgbases the batch cannot start; unchecking brings it back.
TEST(BatchChecklistModelTest, StartIsDisabledAboveTheLimit) {
  BatchChecklistModel model;
  model.setCandidates(singles(BatchChecklistModel::kMaxPkgbases + 1));
  EXPECT_TRUE(model.overLimit());
  model.setChecked(0, false);
  EXPECT_FALSE(model.overLimit());

  model.setCandidates({
      candidate("big", {"a", "b", "c", "d", "e", "f", "g", "h", "i"}),
      candidate("large", {"j", "k", "l", "m", "n", "o", "p", "q"}),
  });
  EXPECT_EQ(model.fileCount(), 17);
  EXPECT_TRUE(model.overLimit());
  model.setChecked(1, false);
  EXPECT_FALSE(model.overLimit());
}

}  // namespace
