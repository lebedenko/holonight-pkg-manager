#include "holonight_packages_build/log_buffer.h"

#include "utf8.h"

namespace holonight_packages_build {
namespace {

constexpr char kEscape = 0x1B;
constexpr char kBell = 0x07;
constexpr std::string_view kReplacement = "\xEF\xBF\xBD";  // U+FFFD

// The length of the escape sequence offset text[offset] (which is ESC).
std::size_t escapeLength(std::string_view text, std::size_t offset) {
  if (offset + 1 >= text.size()) {
    return 1;
  }
  const char kind = text[offset + 1];
  if (kind == '[') {  // CSI: parameters and intermediates, then a final byte 0x40..0x7E
    std::size_t index = offset + 2;
    while (index < text.size() && (text[index] < 0x40 || text[index] > 0x7E)) {
      ++index;
    }
    return std::min(index + 1, text.size()) - offset;
  }
  if (kind == ']') {  // OSC: up to BEL or ESC backslash
    std::size_t index = offset + 2;
    while (index < text.size()) {
      if (text[index] == kBell) {
        return index + 1 - offset;
      }
      if (text[index] == kEscape && index + 1 < text.size() && text[index + 1] == '\\') {
        return index + 2 - offset;
      }
      ++index;
    }
    return text.size() - offset;
  }
  return 2;
}

}  // namespace

std::vector<std::string> LineSplitter::feed(std::string_view chunk) {
  std::vector<std::string> lines;
  for (const char byte : chunk) {
    if (byte == '\n' || byte == '\r') {
      complete(lines);
      continue;
    }
    if (cut_) {
      continue;
    }
    if (current_.size() >= max_bytes_) {
      cut_ = true;
      continue;
    }
    current_.push_back(byte);
  }
  return lines;
}

std::vector<std::string> LineSplitter::finish() {
  std::vector<std::string> lines;
  complete(lines);
  return lines;
}

void LineSplitter::complete(std::vector<std::string>& lines) {
  if (!current_.empty()) {
    if (cut_) {
      current_ += kLineCutMarker;
    }
    lines.push_back(std::move(current_));
  }
  current_.clear();
  cut_ = false;
}

std::string sanitizeLogLine(std::string_view line) {
  std::string result;
  result.reserve(line.size());
  for (std::size_t offset = 0; offset < line.size();) {
    const char byte = line[offset];
    if (byte == kEscape) {
      offset += escapeLength(line, offset);
      continue;
    }
    const auto unsignedByte = static_cast<unsigned char>(byte);
    if (unsignedByte < 0x80) {
      const bool control = (unsignedByte < 0x20 && byte != '\t') || unsignedByte == 0x7F;
      result.push_back(control ? ' ' : byte);
      ++offset;
      continue;
    }
    const std::size_t length = detail::utf8SequenceLength(line, offset);
    if (length == 0) {
      result += kReplacement;
      ++offset;
      continue;
    }
    // C1 control characters (U+0080..U+009F) are two bytes starting with 0xC2.
    if (length == 2 && unsignedByte == 0xC2 && static_cast<unsigned char>(line[offset + 1]) < 0xA0) {
      result.push_back(' ');
    } else {
      result.append(line.substr(offset, length));
    }
    offset += length;
  }
  return result;
}

LogBuffer::LogBuffer(std::size_t maxLines, std::uint64_t maxBytes) : max_lines_(maxLines), max_bytes_(maxBytes) {}

std::uint64_t LogBuffer::append(std::string text) {
  const std::uint64_t sequence = next_++;
  bytes_ += text.size();
  lines_.push_back(LogLine{.sequence = sequence, .text = std::move(text)});
  while (!lines_.empty() && (lines_.size() > max_lines_ || bytes_ > max_bytes_)) {
    bytes_ -= lines_.front().text.size();
    lines_.pop_front();
    ++dropped_;
  }
  return sequence;
}

}  // namespace holonight_packages_build
