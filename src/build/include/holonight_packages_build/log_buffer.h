#pragma once

#include "holonight_packages_build/build_limits.h"

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

// Build output as plain text lines (aur-build-workflow DESIGN 4.7, REQ-F-035, REQ-F-061, REQ-NF-003).
namespace holonight_packages_build {

inline constexpr std::string_view kLineCutMarker = " [line cut at 4 KiB]";

// Cuts a byte stream into lines at '\n' and '\r' (progress bars use '\r') and drops empty lines. A line longer than
// `maxBytes` keeps its first `maxBytes` bytes and the cut marker; the rest up to the next separator is discarded.
class LineSplitter {
 public:
  explicit LineSplitter(std::size_t maxBytes = 4 * 1024) : max_bytes_(maxBytes) {}

  // The complete lines that `chunk` finished.
  [[nodiscard]] std::vector<std::string> feed(std::string_view chunk);
  // The last unterminated line, if any; call once at the end of the stream.
  [[nodiscard]] std::vector<std::string> finish();

 private:
  void complete(std::vector<std::string>& lines);

  std::size_t max_bytes_;
  std::string current_;
  bool cut_ = false;
};

// Invalid UTF-8 becomes U+FFFD, every control character except tab becomes a space, and terminal escape sequences
// (CSI, OSC and two-byte ESC sequences) are removed, so a line is plain text and valid for D-Bus.
[[nodiscard]] std::string sanitizeLogLine(std::string_view line);

struct LogLine {
  std::uint64_t sequence = 0;  // from 1
  std::string text;

  bool operator==(const LogLine&) const = default;
};

// The recent lines of one build: at most `maxLines` lines and `maxBytes` bytes of text. When full, the oldest lines go
// and `dropped()` counts them.
class LogBuffer {
 public:
  explicit LogBuffer(std::size_t maxLines = 5000, std::uint64_t maxBytes = kMiB);

  // Stores a sanitized line and returns its sequence number.
  std::uint64_t append(std::string text);

  [[nodiscard]] const std::deque<LogLine>& lines() const noexcept { return lines_; }
  [[nodiscard]] std::uint64_t dropped() const noexcept { return dropped_; }
  [[nodiscard]] std::uint64_t bytes() const noexcept { return bytes_; }
  [[nodiscard]] std::uint64_t lastSequence() const noexcept { return next_ - 1; }

 private:
  std::size_t max_lines_;
  std::uint64_t max_bytes_;
  std::deque<LogLine> lines_;
  std::uint64_t bytes_ = 0;
  std::uint64_t dropped_ = 0;
  std::uint64_t next_ = 1;
};

}  // namespace holonight_packages_build
