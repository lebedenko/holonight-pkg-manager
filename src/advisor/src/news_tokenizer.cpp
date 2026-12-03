#include "holonight_packages_advisor/arch_news.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_advisor {
namespace {

// Typographic marks that Arch titles may contain next to a package name (D-13), as UTF-8.
// U+2264 and U+2265 appear in real titles ("Update to php \u2265 8.5.12"); written as escapes so that no invisible
// character sits in the source.
constexpr std::array<std::string_view, 12> kUnicodeSeparators{
    "\u00A0", "\u2013", "\u2014", "\u2018", "\u2019", "\u201C",
    "\u201D", "\u2026", "\u00AB", "\u00BB", "\u2264", "\u2265",
};

bool isAsciiSpace(char character) {
  return character == ' ' || character == '\t' || character == '\n' || character == '\r' || character == '\f' ||
         character == '\v';
}

// ASCII punctuation, locale-free: ! to /, : to @, [ to `, { to ~.
bool isAsciiPunctuation(char character) {
  const auto code = static_cast<unsigned char>(character);
  return (code >= 0x21 && code <= 0x2F) || (code >= 0x3A && code <= 0x40) || (code >= 0x5B && code <= 0x60) ||
         (code >= 0x7B && code <= 0x7E);
}

bool isKeptInsideToken(char character) {
  return character == '-' || character == '+' || character == '.' || character == '_';
}

bool isStrippedAtEdges(char character) { return character == '-' || character == '.' || character == '_'; }

char toLowerAscii(char character) {
  return (character >= 'A' && character <= 'Z') ? static_cast<char>(character - 'A' + 'a') : character;
}

// The length of a separator at `position`, or 0.
std::size_t separatorAt(std::string_view title, std::size_t position) {
  const char character = title[position];
  if (isAsciiSpace(character) || (isAsciiPunctuation(character) && !isKeptInsideToken(character))) {
    return 1;
  }
  if (static_cast<unsigned char>(character) < 0x80U) {  // every Unicode separator starts with a UTF-8 lead byte
    return 0;
  }
  for (const std::string_view separator : kUnicodeSeparators) {
    if (title.substr(position).starts_with(separator)) {
      return separator.size();
    }
  }
  return 0;
}

void appendToken(std::string_view raw, std::vector<std::string>& tokens) {
  while (!raw.empty() && isStrippedAtEdges(raw.front())) {
    raw.remove_prefix(1);
  }
  while (!raw.empty() && isStrippedAtEdges(raw.back())) {
    raw.remove_suffix(1);
  }
  if (raw.empty()) {
    return;
  }
  std::string token;
  token.reserve(raw.size());
  for (const char character : raw) {
    token.push_back(toLowerAscii(character));
  }
  tokens.push_back(std::move(token));
}

}  // namespace

std::vector<std::string> tokenizeTitle(std::string_view title) {
  std::vector<std::string> tokens;
  std::size_t start = 0;
  std::size_t position = 0;
  while (position < title.size()) {
    const std::size_t separator = separatorAt(title, position);
    if (separator == 0) {
      ++position;
      continue;
    }
    appendToken(title.substr(start, position - start), tokens);
    position += separator;
    start = position;
  }
  appendToken(title.substr(start), tokens);
  return tokens;
}

bool isManualInterventionTitle(std::string_view title) {
  std::string normalized;
  normalized.reserve(title.size());
  for (const char character : title) {
    if (isAsciiSpace(character)) {
      if (!normalized.empty() && normalized.back() != ' ') {
        normalized.push_back(' ');
      }
    } else {
      normalized.push_back(toLowerAscii(character));
    }
  }
  return normalized.contains("manual intervention");
}

}  // namespace holonight_packages_advisor
