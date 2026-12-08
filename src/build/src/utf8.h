#pragma once

#include <cstddef>
#include <string_view>

namespace holonight_packages_build::detail {

// The length of the valid UTF-8 sequence that starts offset text[offset], or 0 when it is not valid (overlong forms,
// surrogates and code points above U+10FFFF are invalid).
[[nodiscard]] inline std::size_t utf8SequenceLength(std::string_view text, std::size_t offset) noexcept {
  const auto byte = [&](std::size_t index) { return static_cast<unsigned char>(text[index]); };
  const unsigned char lead = byte(offset);
  if (lead < 0x80) {
    return 1;
  }
  std::size_t length = 0;
  unsigned char low = 0x80;
  unsigned char high = 0xBF;
  if (lead >= 0xC2 && lead <= 0xDF) {
    length = 2;
  } else if (lead >= 0xE0 && lead <= 0xEF) {
    length = 3;
    low = lead == 0xE0 ? 0xA0 : 0x80;
    high = lead == 0xED ? 0x9F : 0xBF;
  } else if (lead >= 0xF0 && lead <= 0xF4) {
    length = 4;
    low = lead == 0xF0 ? 0x90 : 0x80;
    high = lead == 0xF4 ? 0x8F : 0xBF;
  } else {
    return 0;
  }
  if (offset + length > text.size()) {
    return 0;
  }
  if (byte(offset + 1) < low || byte(offset + 1) > high) {
    return 0;
  }
  for (std::size_t index = 2; index < length; ++index) {
    if (byte(offset + index) < 0x80 || byte(offset + index) > 0xBF) {
      return 0;
    }
  }
  return length;
}

[[nodiscard]] inline bool isValidUtf8(std::string_view text) noexcept {
  for (std::size_t offset = 0; offset < text.size();) {
    const std::size_t length = utf8SequenceLength(text, offset);
    if (length == 0) {
      return false;
    }
    offset += length;
  }
  return true;
}

}  // namespace holonight_packages_build::detail
