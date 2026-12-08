// aur-build-workflow T-046 (REQ-F-035, REQ-F-038, REQ-NF-003): the build log mirror.
#include "BuildLogModel.h"

#include <QSignalSpy>

#include <gtest/gtest.h>
#include <string>

namespace {

using holonight_packages_domain::BuildAttachReply;
using holonight_packages_domain::BuildLogLine;

BuildLogLine line(std::uint64_t sequence) { return {.sequence = sequence, .text = "line " + std::to_string(sequence)}; }

TEST(BuildLogModelTest, GapIsRefilledByAttachAfterSeq) {
  BuildLogModel model;
  QSignalSpy gaps(&model, &BuildLogModel::gapDetected);
  model.apply(line(1));
  model.apply(line(2));
  model.apply(line(5));  // 3 and 4 were not admitted by the service's bucket
  model.apply(line(6));
  ASSERT_EQ(gaps.count(), 1);  // one request for one gap
  EXPECT_EQ(gaps.front().front().toULongLong(), 2U);
  EXPECT_EQ(model.rowCount(), 2);

  model.refill(
      {.result = {}, .next_seq = 7, .dropped = 0, .lines = {line(3), line(4), line(5), line(6)}, .live = true});
  ASSERT_EQ(model.rowCount(), 6);
  for (int row = 0; row < 6; ++row) {
    EXPECT_EQ(model.data(model.index(row), BuildLogModel::SequenceRole).toULongLong(), std::uint64_t(row + 1));
  }
  model.apply(line(6));  // a late signal of a refilled line is ignored
  model.apply(line(7));
  EXPECT_EQ(model.rowCount(), 7);
  EXPECT_EQ(model.lastSequence(), 7U);
  EXPECT_TRUE(model.earlierLinesText().isEmpty());
}

TEST(BuildLogModelTest, DroppedLinesGiveTheEarlierLinesText) {
  BuildLogModel model;
  model.refill({.result = {}, .next_seq = 103, .dropped = 100, .lines = {line(101), line(102)}, .live = true});
  EXPECT_EQ(model.rowCount(), 2);
  EXPECT_EQ(model.hiddenLines(), 100U);
  EXPECT_EQ(model.earlierLinesText(), QStringLiteral("100 earlier lines are not shown"));
}

TEST(BuildLogModelTest, TheMirrorIsBoundedByLinesAndBytes) {
  BuildLogModel model;
  for (std::uint64_t sequence = 1; sequence <= BuildLogModel::kMaxLines + 10; ++sequence) {
    model.apply(line(sequence));
  }
  EXPECT_EQ(static_cast<std::size_t>(model.rowCount()), BuildLogModel::kMaxLines);
  EXPECT_EQ(model.hiddenLines(), 10U);
  EXPECT_EQ(model.data(model.index(0), BuildLogModel::SequenceRole).toULongLong(), 11U);

  BuildLogModel wide;
  const std::string big(300 * 1024, 'x');
  for (std::uint64_t sequence = 1; sequence <= 5; ++sequence) {
    wide.apply({.sequence = sequence, .text = big});
  }
  EXPECT_EQ(wide.rowCount(), 3);  // 1 MiB holds three of them
  EXPECT_EQ(wide.hiddenLines(), 2U);
}

}  // namespace
