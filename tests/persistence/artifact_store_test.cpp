#include "holonight_packages_persistence/artifact_store.h"

#include <QTemporaryDir>

#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::ArtifactFile;
using holonight_packages_domain::ArtifactRecord;
using holonight_packages_domain::OutputKind;

constexpr std::uint64_t kGiB = std::uint64_t{1024} * 1024 * 1024;
constexpr std::int64_t kSevenDays = std::int64_t{7} * 24 * 3600;
// SHA-256 of "abc".
constexpr std::string_view kAbcDigest = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

std::string idOf(int number) {
  std::string digits = std::to_string(number);
  return std::string(32 - digits.size(), '0') + digits;
}

class ArtifactStoreTest : public ::testing::Test {
 protected:
  QTemporaryDir temp_;
  std::filesystem::path root_ = std::filesystem::path(temp_.path().toStdString());
  std::filesystem::path artifacts_ = root_ / "cache" / "artifacts";
  std::filesystem::path pkgdest_ = root_ / "pkgdest";

  void SetUp() override { std::filesystem::create_directories(pkgdest_); }

  [[nodiscard]] std::filesystem::path output(const std::string& name, const std::string& content = "abc") const {
    const auto path = pkgdest_ / name;
    std::ofstream(path) << content;
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
                                           std::filesystem::perms::group_read | std::filesystem::perms::others_read);
    return path;
  }

  // Moves files in and commits a record created at `createdAt`.
  static ArtifactRecord keep(ArtifactStore& store, int number, const std::vector<std::filesystem::path>& files,
                             std::int64_t createdAt) {
    auto kept = store.moveIn(idOf(number), files);
    EXPECT_TRUE(kept.has_value());
    ArtifactRecord record{
        .build = idOf(number),
        .pkgbase = "tool",
        .commit = std::string(40, 'c'),
        .created_at = createdAt,
        .files = kept.value_or(std::vector<ArtifactFile>{}),
    };
    for (ArtifactFile& file : record.files) {
      file.pkgname = "tool";
      file.pkgbase = "tool";
      file.version = "1.0-1";
      file.arch = "x86_64";
    }
    EXPECT_TRUE(store.commit(record).has_value());
    return record;
  }
};

unsigned modeOf(const std::filesystem::path& path) {
  struct stat status{};
  EXPECT_EQ(::lstat(path.c_str(), &status), 0) << path;
  return status.st_mode & 07777U;
}

// aur-build-workflow T-023, REQ-F-043, REQ-F-039, REQ-NF-006.
TEST_F(ArtifactStoreTest, AnArtifactSurvivesARestart) {
  ArtifactRecord kept;
  {
    ArtifactStore store(artifacts_);
    kept = keep(store, 1, {output("tool-1.0-1-x86_64.pkg.tar.zst")}, 1000);
  }
  ASSERT_EQ(kept.files.size(), 1U);
  EXPECT_EQ(kept.files.front().sha256, kAbcDigest);
  EXPECT_EQ(kept.files.front().size, 3U);
  EXPECT_FALSE(std::filesystem::exists(pkgdest_ / "tool-1.0-1-x86_64.pkg.tar.zst"));

  const ArtifactStore restarted(artifacts_);
  const auto records = restarted.list();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records.front(), kept);
  EXPECT_EQ(modeOf(artifacts_), 0700U);
  EXPECT_EQ(modeOf(artifacts_ / idOf(1)), 0700U);
  EXPECT_EQ(modeOf(artifacts_ / idOf(1) / "tool-1.0-1-x86_64.pkg.tar.zst"), 0600U);
  EXPECT_EQ(modeOf(artifacts_ / idOf(1) / "artifact.json"), 0600U);
}

TEST_F(ArtifactStoreTest, SevenDaysAndOneSecondRemovesFileAndRecord) {
  ArtifactStore store(artifacts_);
  keep(store, 1, {output("tool-1.0-1-x86_64.pkg.tar.zst")}, 1000);
  EXPECT_TRUE(store.sweep(1000 + kSevenDays, {}).empty());
  EXPECT_TRUE(store.load(idOf(1)).has_value());
  EXPECT_EQ(store.sweep(1000 + kSevenDays + 1, {}), std::vector<std::string>{idOf(1)});
  EXPECT_FALSE(store.load(idOf(1)).has_value());
  EXPECT_FALSE(std::filesystem::exists(artifacts_ / idOf(1)));
}

TEST_F(ArtifactStoreTest, ASweepRemovesADirectoryWithoutARecordUnlessItIsKept) {
  ArtifactStore store(artifacts_);
  ASSERT_TRUE(store.moveIn(idOf(1), {output("a.pkg.tar.zst")}).has_value());
  ASSERT_TRUE(store.moveIn(idOf(2), {output("b.pkg.tar.zst")}).has_value());
  EXPECT_EQ(store.sweep(0, {idOf(2)}), std::vector<std::string>{idOf(1)});
  EXPECT_TRUE(std::filesystem::exists(artifacts_ / idOf(2) / "b.pkg.tar.zst"));
}

TEST_F(ArtifactStoreTest, TheTotalOver5GibIsRefused) {
  ArtifactStore store(artifacts_);
  const auto big = output("big.pkg.tar.zst");
  std::filesystem::resize_file(big, (4 * kGiB) + (kGiB / 2));  // sparse
  // Recorded without hashing 4.5 GiB: commit() checks the size, not the digest.
  std::filesystem::create_directories(artifacts_ / idOf(1));
  std::filesystem::rename(big, artifacts_ / idOf(1) / "big.pkg.tar.zst");
  ASSERT_TRUE(store
                  .commit(ArtifactRecord{
                      .build = idOf(1),
                      .pkgbase = "big",
                      .commit = std::string(40, 'c'),
                      .created_at = 1,
                      .files = {ArtifactFile{
                          .file_name = "big.pkg.tar.zst",
                          .pkgname = "big",
                          .pkgbase = "big",
                          .version = "1-1",
                          .arch = "x86_64",
                          .sha256 = std::string(kAbcDigest),
                          .kind = OutputKind::Regular,
                          .size = (4 * kGiB) + (kGiB / 2),
                      }},
                  })
                  .has_value());
  EXPECT_EQ(store.totalBytes() / kGiB, 4U);

  const auto next = output("next.pkg.tar.zst");
  std::filesystem::resize_file(next, kGiB);
  EXPECT_EQ(store.moveIn(idOf(2), {next}).error(), MoveInError::StoreFull);
  EXPECT_TRUE(std::filesystem::exists(next));  // nothing was moved
  EXPECT_FALSE(std::filesystem::exists(artifacts_ / idOf(2)));
}

TEST_F(ArtifactStoreTest, DiscardDeletesTheFilesAndTheRecord) {
  ArtifactStore store(artifacts_);
  keep(store, 1, {output("tool-1.0-1-x86_64.pkg.tar.zst"), output("tool-debug-1.0-1-x86_64.pkg.tar.zst")}, 1000);
  keep(store, 2, {output("other-1-1-x86_64.pkg.tar.zst")}, 1001);
  EXPECT_TRUE(store.discard(idOf(1)));
  EXPECT_FALSE(std::filesystem::exists(artifacts_ / idOf(1)));
  EXPECT_FALSE(store.load(idOf(1)).has_value());
  EXPECT_TRUE(store.load(idOf(2)).has_value());
  EXPECT_FALSE(store.discard(idOf(1)));
  EXPECT_FALSE(store.discard("../.."));
}

TEST_F(ArtifactStoreTest, LinksSpecialFilesAndTooManyFilesAreRefused) {
  ArtifactStore store(artifacts_, ArtifactStoreLimits{
                                      .total_max = kGiB,
                                      .files_max = 2,
                                      .lifetime = std::chrono::seconds(kSevenDays),
                                      .record_file_max = 256 * 1024,
                                  });
  const auto target = output("target");
  std::filesystem::create_symlink(target, pkgdest_ / "link.pkg.tar.zst");
  EXPECT_EQ(store.moveIn(idOf(1), {pkgdest_ / "link.pkg.tar.zst"}).error(), MoveInError::NotRegular);
  std::filesystem::create_directory(pkgdest_ / "dir.pkg.tar.zst");
  EXPECT_EQ(store.moveIn(idOf(1), {pkgdest_ / "dir.pkg.tar.zst"}).error(), MoveInError::NotRegular);
  EXPECT_EQ(store.moveIn(idOf(1), {output("a"), output("b"), output("c")}).error(), MoveInError::TooManyFiles);
  EXPECT_FALSE(store.moveIn("not-an-id", {output("d")}).has_value());
  EXPECT_FALSE(std::filesystem::exists(artifacts_));
}

TEST_F(ArtifactStoreTest, TheReaderRejectsSeparatorsDuplicatesAndSizeChanges) {
  ArtifactStore store(artifacts_);
  ArtifactRecord record = keep(store, 1, {output("a.pkg.tar.zst"), output("b.pkg.tar.zst")}, 1000);
  ArtifactRecord duplicate = record;
  duplicate.files[1].file_name = "a.pkg.tar.zst";
  EXPECT_FALSE(store.commit(duplicate).has_value());
  ArtifactRecord separator = record;
  separator.files[1].file_name = "../b.pkg.tar.zst";
  EXPECT_FALSE(store.commit(separator).has_value());

  std::ofstream(artifacts_ / idOf(1) / "b.pkg.tar.zst", std::ios::app) << "more";
  EXPECT_FALSE(store.load(idOf(1)).has_value());
  EXPECT_FALSE(store.open(idOf(1), "a.pkg.tar.zst").has_value());
}

TEST_F(ArtifactStoreTest, OpenGivesAReadOnlyDescriptorOfAKeptFile) {
  ArtifactStore store(artifacts_);
  keep(store, 1, {output("a.pkg.tar.zst")}, 1000);
  auto file = store.open(idOf(1), "a.pkg.tar.zst");
  ASSERT_TRUE(file.has_value()) << file.error();
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): fcntl(2) is variadic.
  EXPECT_EQ(::fcntl(file->descriptor(), F_GETFL) & O_ACCMODE, O_RDONLY);
  EXPECT_FALSE(store.open(idOf(1), "artifact.json").has_value());
  EXPECT_FALSE(store.open(idOf(2), "a.pkg.tar.zst").has_value());
}

}  // namespace
}  // namespace holonight_packages_persistence
