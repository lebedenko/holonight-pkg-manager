#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The file listing of a review (aur-build-workflow DESIGN 5.3, REQ-F-019, REQ-F-020).
namespace holonight_packages_build {

// Text is shown; Binary is listed with its size and SHA-256 and never rendered; Other (a symbolic link, a submodule,
// or a blob too large to hash) is listed with its size only.
enum class ReviewEntryKind : std::uint8_t { Text, Binary, Other };

// One line of `git ls-tree -r -z --long <commit>`.
struct TreeEntry {
  std::string mode;    // "100644", "100755", "120000", "160000"
  std::string type;    // "blob" or "commit"
  std::string object;  // full object id
  std::uint64_t size = 0;
  std::string path;

  bool operator==(const TreeEntry&) const = default;
};

// One entry of `git diff --raw -z --no-renames --no-abbrev <baseline> <commit>`.
struct DiffEntry {
  char status = 'M';  // 'A', 'M', 'D' or 'T'
  std::string old_mode;
  std::string new_mode;
  std::string old_object;
  std::string new_object;
  std::string path;

  bool operator==(const DiffEntry&) const = default;
};

struct ReviewEntry {
  std::string path;
  std::string object;
  std::uint64_t size = 0;
  ReviewEntryKind kind = ReviewEntryKind::Text;
  std::string sha256;  // Binary only
  char change = 0;     // 0 in a full review; the diff status in a diff review

  bool operator==(const ReviewEntry&) const = default;
};

// nullopt for a malformed listing (a missing field, a size that is not a number, an empty path).
[[nodiscard]] std::optional<std::vector<TreeEntry>> parseLsTree(std::string_view output);
// nullopt for malformed output. Keeps only entries that change something: an entry whose objects and modes are equal
// on both sides is dropped, as is any status other than A, M, D and T.
[[nodiscard]] std::optional<std::vector<DiffEntry>> parseRawDiff(std::string_view output);

// Binary when the first `probeBytes` hold a NUL, or when `content` (the bytes read, at most the review text cap) is
// not valid UTF-8. A sequence cut by the end of a truncated read is not counted as invalid when `truncated` is true.
[[nodiscard]] ReviewEntryKind classifyBlob(std::string_view content, std::size_t probeBytes = 8000,
                                           bool truncated = false);

// A tree entry that is not a regular blob (a symbolic link or a submodule) is Other before any content is read.
[[nodiscard]] bool isRegularBlob(const TreeEntry& entry);

// REQ-F-019: every .install file first (path order), then PKGBUILD, then .SRCINFO, then the other files in path order.
void orderReviewEntries(std::vector<ReviewEntry>& entries);

}  // namespace holonight_packages_build
