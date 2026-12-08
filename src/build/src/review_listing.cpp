#include "holonight_packages_build/review_listing.h"

#include "utf8.h"

#include <algorithm>
#include <cstdint>
#include <tuple>

namespace holonight_packages_build {
namespace {

// Splits NUL-terminated records; the last record may lack its NUL.
std::vector<std::string_view> records(std::string_view output) {
  std::vector<std::string_view> result;
  while (!output.empty()) {
    const auto end = output.find('\0');
    result.push_back(output.substr(0, end));
    output = end == std::string_view::npos ? std::string_view{} : output.substr(end + 1);
  }
  return result;
}

std::string_view nextField(std::string_view& text) {
  while (!text.empty() && text.front() == ' ') {
    text.remove_prefix(1);
  }
  const auto end = text.find(' ');
  const std::string_view field = text.substr(0, end);
  text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
  return field;
}

// A decimal size without sign or spaces; nullopt on anything else or on overflow.
std::optional<std::uint64_t> parseSize(std::string_view text) {
  std::uint64_t value = 0;
  for (const char digit : text) {
    if (digit < '0' || digit > '9' || value > (UINT64_MAX - 9) / 10) {
      return std::nullopt;
    }
    value = (value * 10) + static_cast<std::uint64_t>(digit - '0');
  }
  return value;
}

int rank(std::string_view path) {
  if (path.ends_with(".install")) {
    return 0;
  }
  if (path == "PKGBUILD") {
    return 1;
  }
  if (path == ".SRCINFO") {
    return 2;
  }
  return 3;
}

}  // namespace

std::optional<std::vector<TreeEntry>> parseLsTree(std::string_view output) {
  std::vector<TreeEntry> entries;
  for (const std::string_view record : records(output)) {
    const auto tab = record.find('\t');
    if (tab == std::string_view::npos || tab + 1 >= record.size()) {
      return std::nullopt;
    }
    std::string_view head = record.substr(0, tab);
    TreeEntry entry;
    entry.mode = std::string(nextField(head));
    entry.type = std::string(nextField(head));
    entry.object = std::string(nextField(head));
    const std::string_view size = nextField(head);
    entry.path = std::string(record.substr(tab + 1));
    if (entry.mode.empty() || entry.type.empty() || entry.object.empty() || size.empty() || !head.empty()) {
      return std::nullopt;
    }
    if (size != "-") {
      const auto parsed = parseSize(size);
      if (!parsed) {
        return std::nullopt;
      }
      entry.size = *parsed;
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

std::optional<std::vector<DiffEntry>> parseRawDiff(std::string_view output) {
  const auto parts = records(output);
  if (parts.size() % 2 != 0) {
    return std::nullopt;
  }
  std::vector<DiffEntry> entries;
  for (std::size_t index = 0; index < parts.size(); index += 2) {
    std::string_view head = parts[index];
    if (!head.starts_with(':') || parts[index + 1].empty()) {
      return std::nullopt;
    }
    head.remove_prefix(1);
    DiffEntry entry;
    entry.old_mode = std::string(nextField(head));
    entry.new_mode = std::string(nextField(head));
    entry.old_object = std::string(nextField(head));
    entry.new_object = std::string(nextField(head));
    const std::string_view status = nextField(head);
    if (entry.new_object.empty() || status.empty() || !head.empty()) {
      return std::nullopt;
    }
    entry.status = status.front();
    entry.path = std::string(parts[index + 1]);
    const bool known = entry.status == 'A' || entry.status == 'M' || entry.status == 'D' || entry.status == 'T';
    const bool changed = entry.old_object != entry.new_object || entry.old_mode != entry.new_mode;
    if (known && changed) {
      entries.push_back(std::move(entry));
    }
  }
  return entries;
}

ReviewEntryKind classifyBlob(std::string_view content, std::size_t probeBytes, bool truncated) {
  if (content.substr(0, probeBytes).contains('\0')) {
    return ReviewEntryKind::Binary;
  }
  if (truncated) {
    // Drop at most three trailing bytes of a sequence that the read cut.
    std::size_t keep = content.size();
    for (std::size_t back = 1; back <= 3 && back <= content.size(); ++back) {
      const auto byte = static_cast<unsigned char>(content[content.size() - back]);
      if ((byte & 0xC0U) == 0xC0U) {
        keep = content.size() - back;
        break;
      }
      if ((byte & 0x80U) == 0) {
        break;
      }
    }
    content = content.substr(0, keep);
  }
  return detail::isValidUtf8(content) ? ReviewEntryKind::Text : ReviewEntryKind::Binary;
}

bool isRegularBlob(const TreeEntry& entry) {
  return entry.type == "blob" && (entry.mode == "100644" || entry.mode == "100755");
}

void orderReviewEntries(std::vector<ReviewEntry>& entries) {
  std::ranges::stable_sort(entries, [](const ReviewEntry& left, const ReviewEntry& right) {
    return std::make_tuple(rank(left.path), std::string_view(left.path)) <
           std::make_tuple(rank(right.path), std::string_view(right.path));
  });
}

}  // namespace holonight_packages_build
