#include "FdStager.h"
#include "StagingRoots.h"

#include <QCryptographicHash>
#include <QTemporaryDir>

#include <array>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace holonight_helper {
namespace {

namespace fs = std::filesystem;
using holonight_packages_application::OwnedDescriptor;
using holonight_packages_application::StageInput;
using holonight_packages_domain::TransactionErrorCode;

std::string readFile(const fs::path& path) {
  std::ifstream stream(path, std::ios::binary);
  std::ostringstream text;
  text << stream.rdbuf();
  return text.str();
}

std::string sha256(const std::string& bytes) {
  return QCryptographicHash::hash(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())),
                                  QCryptographicHash::Sha256)
      .toHex()
      .toStdString();
}

// open(2) is variadic; every test opens through this one place.
int openReadOnly(const std::filesystem::path& path, int flags = 0) {
  return ::open(path.c_str(), O_RDONLY | O_CLOEXEC | flags);  // NOLINT(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
}

class FdStagerTest : public ::testing::Test {
 public:
  [[nodiscard]] fs::path base() const { return {directory_.path().toStdString()}; }
  [[nodiscard]] fs::path state() const { return base() / "state"; }

  [[nodiscard]] fs::path writeSource(const std::string& name, const std::string& bytes) const {
    const fs::path path = base() / name;
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
  }

  static StageInput input(const std::string& name, const fs::path& path) {
    return StageInput{.name = name, .descriptor = OwnedDescriptor(openReadOnly(path))};
  }

  [[nodiscard]] std::size_t stagingRootCount() const {
    std::size_t count = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(state(), error)) {
      count += entry.path().filename().string().starts_with("local-") ? 1U : 0U;
    }
    return count;
  }

  QTemporaryDir directory_;
  StagingRoots roots_{state()};
};

// aur-build-workflow T-004, REQ-F-049: the copy is private to the helper, and the install reads only the copy.
TEST_F(FdStagerTest, TheCopyIsRootOwnedAndTheInstallEqualsTheCopy) {
  const std::string bytes(3U << 20U, 'p');  // three chunks
  const fs::path source = writeSource("tool.pkg.tar.zst", bytes);
  FdStager stager(roots_);
  std::vector<StageInput> inputs;
  inputs.push_back(input("tool", source));
  const auto staged = stager.stage(std::move(inputs));
  ASSERT_TRUE(staged.has_value());
  ASSERT_EQ(staged->files.size(), 1U);
  const auto& file = staged->files.front();
  EXPECT_EQ(file.path.parent_path(), staged->root);
  EXPECT_EQ(file.path.filename(), "0.pkg");
  EXPECT_EQ(file.size, bytes.size());
  EXPECT_EQ(file.sha256, sha256(bytes));
  EXPECT_EQ(readFile(file.path), bytes);
  struct stat status{};
  ASSERT_EQ(::stat(file.path.c_str(), &status), 0);
  EXPECT_EQ(status.st_mode & 0777, 0600U);
  EXPECT_EQ(status.st_uid, ::geteuid());  // root in production
}

TEST_F(FdStagerTest, ASourceChangedAfterTheCopyDoesNotChangeTheStagedCopy) {
  const fs::path source = writeSource("tool.pkg", "original");
  FdStager stager(roots_);
  std::vector<StageInput> inputs;
  inputs.push_back(input("tool", source));
  const auto staged = stager.stage(std::move(inputs));
  ASSERT_TRUE(staged.has_value());
  std::ofstream(source, std::ios::binary | std::ios::trunc) << "swapped!";
  EXPECT_EQ(readFile(staged->files.front().path), "original");
  EXPECT_EQ(staged->files.front().sha256, sha256("original"));
}

TEST_F(FdStagerTest, TheSharedFileOffsetIsNotUsed) {
  const fs::path source = writeSource("tool.pkg", "0123456789");
  OwnedDescriptor descriptor(openReadOnly(source));
  ASSERT_EQ(::lseek(descriptor.get(), 7, SEEK_SET), 7);  // as if the caller had read part of it
  std::vector<StageInput> inputs;
  inputs.push_back(StageInput{.name = "tool", .descriptor = std::move(descriptor)});
  FdStager stager(roots_);
  const auto staged = stager.stage(std::move(inputs));
  ASSERT_TRUE(staged.has_value());
  EXPECT_EQ(readFile(staged->files.front().path), "0123456789");
}

TEST_F(FdStagerTest, APipeDescriptorIsPackageFileInvalid) {
  std::array<int, 2> ends{-1, -1};
  ASSERT_EQ(::pipe2(ends.data(), O_CLOEXEC), 0);
  const OwnedDescriptor writer(ends[1]);
  std::vector<StageInput> inputs;
  inputs.push_back(StageInput{.name = "tool", .descriptor = OwnedDescriptor(ends[0])});
  FdStager stager(roots_);
  const auto staged = stager.stage(std::move(inputs));
  ASSERT_FALSE(staged.has_value());
  EXPECT_EQ(staged.error().code, TransactionErrorCode::PackageFileInvalid);
  EXPECT_EQ(staged.error().names, std::vector<std::string>{"tool"});
  EXPECT_EQ(stagingRootCount(), 0U);
}

TEST_F(FdStagerTest, ADirectoryOrAClosedDescriptorIsPackageFileInvalid) {
  FdStager stager(roots_);
  std::vector<StageInput> directory;
  directory.push_back(StageInput{.name = "dir", .descriptor = OwnedDescriptor(openReadOnly(base()))});
  EXPECT_EQ(stager.stage(std::move(directory)).error().code, TransactionErrorCode::PackageFileInvalid);
  std::vector<StageInput> closed;
  closed.push_back(StageInput{.name = "closed", .descriptor = OwnedDescriptor()});
  EXPECT_EQ(stager.stage(std::move(closed)).error().code, TransactionErrorCode::PackageFileInvalid);
}

TEST_F(FdStagerTest, TheSizeAndCountCapsRefuseBeforeAnythingIsStaged) {
  const fs::path small = writeSource("a.pkg", std::string(10, 'a'));
  const fs::path large = writeSource("b.pkg", std::string(11, 'b'));
  FdStager stager(roots_,
                  StagingLimits{.max_file_bytes = 10, .max_total_bytes = 15, .reserve_bytes = 0, .max_files = 2});
  std::vector<StageInput> tooLarge;
  tooLarge.push_back(input("b", large));
  EXPECT_EQ(stager.stage(std::move(tooLarge)).error().names, std::vector<std::string>{"b"});
  std::vector<StageInput> tooMuch;
  tooMuch.push_back(input("a", small));
  tooMuch.push_back(input("a2", small));
  EXPECT_EQ(stager.stage(std::move(tooMuch)).error().names, std::vector<std::string>{"a2"});
  std::vector<StageInput> tooMany;
  for (const char* name : {"x", "y", "z"}) {
    tooMany.push_back(input(name, small));
  }
  EXPECT_EQ(stager.stage(std::move(tooMany)).error().code, TransactionErrorCode::PackageFileInvalid);
  EXPECT_EQ(stager.stage({}).error().code, TransactionErrorCode::PackageFileInvalid);
  EXPECT_EQ(stagingRootCount(), 0U);
}

TEST_F(FdStagerTest, NotEnoughFreeSpaceIsDiskSpaceAndLeavesNoRoot) {
  const fs::path source = writeSource("tool.pkg", std::string(100, 't'));
  FdStager stager(roots_,
                  StagingLimits{.max_file_bytes = 1000, .max_total_bytes = 1000, .reserve_bytes = 50, .max_files = 4},
                  [](const fs::path&) { return std::optional<std::uint64_t>(149); });
  std::vector<StageInput> inputs;
  inputs.push_back(input("tool", source));
  const auto staged = stager.stage(std::move(inputs));
  ASSERT_FALSE(staged.has_value());
  EXPECT_EQ(staged.error().code, TransactionErrorCode::DiskSpace);
  EXPECT_EQ(stagingRootCount(), 0U);
}

TEST_F(FdStagerTest, SeveralFilesKeepTheirOrderAndDiscardRemovesTheRoot) {
  const fs::path first = writeSource("a.pkg", "first");
  const fs::path second = writeSource("b.pkg", "second");
  FdStager stager(roots_);
  std::vector<StageInput> inputs;
  inputs.push_back(input("a", first));
  inputs.push_back(input("b", second));
  const auto staged = stager.stage(std::move(inputs));
  ASSERT_TRUE(staged.has_value());
  ASSERT_EQ(staged->files.size(), 2U);
  EXPECT_EQ(readFile(staged->files[0].path), "first");
  EXPECT_EQ(readFile(staged->files[1].path), "second");
  stager.discard(staged->root);
  EXPECT_FALSE(fs::exists(staged->root));
}

}  // namespace
}  // namespace holonight_helper
