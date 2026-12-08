#include "holonight_packages_build/log_buffer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <string>

namespace holonight_packages_build {
namespace {

using namespace std::string_literals;
using ::testing::ElementsAre;

// aur-build-workflow T-017, REQ-F-035, REQ-NF-003.
TEST(LogBufferTest, AHundredThousandLinesKeepTheBoundAndCountTheDrops) {
  LogBuffer buffer;
  LineSplitter splitter;
  for (int index = 1; index <= 100000; ++index) {
    for (std::string& line : splitter.feed("line " + std::to_string(index) + "\n")) {
      buffer.append(sanitizeLogLine(line));
    }
  }
  EXPECT_EQ(buffer.lines().size(), 5000U);
  EXPECT_EQ(buffer.dropped(), 95000U);
  EXPECT_EQ(buffer.lastSequence(), 100000U);
  EXPECT_EQ(buffer.lines().front().sequence, 95001U);
  EXPECT_EQ(buffer.lines().back().text, "line 100000");
}

TEST(LogBufferTest, TenMibOfOutputKeepsFiveThousandLinesAndOneMiBAndCuts64KiBTo4KiB) {
  LogBuffer buffer;
  LineSplitter splitter;
  const std::string longLine(64 * 1024, 'x');
  const std::string shortLine = std::string(249, 'y') + "\n";  // 250 bytes: 5 000 of them exceed 1 MiB
  std::string firstCut;
  std::uint64_t total = 0;
  std::uint64_t accepted = 0;
  const auto feed = [&](std::string_view chunk) {
    total += chunk.size();
    for (std::string& line : splitter.feed(chunk)) {
      if (firstCut.empty() && line.starts_with('x')) {
        firstCut = line;
      }
      buffer.append(sanitizeLogLine(line));
      ++accepted;
    }
  };
  feed(longLine + "\r");
  while (total < 10 * kMiB) {
    feed(shortLine);
  }
  EXPECT_EQ(firstCut.size(), 4096 + kLineCutMarker.size());
  EXPECT_TRUE(firstCut.ends_with(kLineCutMarker));
  EXPECT_LE(buffer.lines().size(), 5000U);
  EXPECT_LE(buffer.bytes(), kMiB);
  EXPECT_GT(buffer.lines().size(), 4000U);  // the byte bound, not a smaller line count, stops it
  EXPECT_EQ(buffer.dropped() + buffer.lines().size(), accepted);
}

TEST(LogBufferTest, ControlCharactersAndEscapesBecomeSpaces) {
  EXPECT_EQ(sanitizeLogLine("\x1b[1;32m==>\x1b[0m Making package"), "==> Making package");
  EXPECT_EQ(sanitizeLogLine("a\tb\x01"
                            "c\x7f"
                            "d"),
            "a\tb c d");
  EXPECT_EQ(sanitizeLogLine("\x1b]8;;https://evil\x07link\x1b]8;;\x1b\\"), "link");
  EXPECT_EQ(sanitizeLogLine("bad \xff byte"), "bad \xEF\xBF\xBD byte");
  EXPECT_EQ(sanitizeLogLine("caf\xC3\xA9"), "caf\xC3\xA9");
  EXPECT_EQ(sanitizeLogLine("c1\xC2\x9B"
                            "x"),
            "c1 x");
  EXPECT_EQ(sanitizeLogLine("<b>bold</b>"), "<b>bold</b>");  // plain text: markup stays literal
}

TEST(LogBufferTest, TheSplitterCutsAtNewlineAndCarriageReturnAndDropsEmptyLines) {
  LineSplitter splitter(8);
  EXPECT_THAT(splitter.feed("one\r\ntwo\n\n thr"), ElementsAre("one", "two"));
  EXPECT_THAT(
      splitter.feed("ee\rprogress 10%\rprogress 100%\n"),
      ElementsAre(" three", "progress" + std::string(kLineCutMarker), "progress" + std::string(kLineCutMarker)));
  EXPECT_THAT(splitter.feed("tail"), ElementsAre());
  EXPECT_THAT(splitter.finish(), ElementsAre("tail"));
}

}  // namespace
}  // namespace holonight_packages_build
