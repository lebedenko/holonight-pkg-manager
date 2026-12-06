#include "FdStager.h"

#include <QCryptographicHash>

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <span>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <utility>

namespace holonight_helper {
namespace {

namespace fs = std::filesystem;
using holonight_packages_application::OwnedDescriptor;
using holonight_packages_application::StagedFile;
using holonight_packages_application::StagedPackages;
using holonight_packages_application::StageInput;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;

constexpr std::size_t kChunk = std::size_t{1} << 20U;

TransactionFailure failure(TransactionErrorCode code, std::vector<std::string> names = {}) {
  return TransactionFailure{.code = code, .names = std::move(names), .choices = {}};
}

std::optional<std::uint64_t> statvfsFreeBytes(const fs::path& path) {
  struct statvfs info{};
  if (::statvfs(path.c_str(), &info) != 0) {
    return std::nullopt;
  }
  return static_cast<std::uint64_t>(info.f_bavail) * info.f_frsize;
}

std::optional<struct stat> regularFile(int descriptor) {
  struct stat status{};
  if (descriptor < 0 || ::fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0) {
    return std::nullopt;
  }
  return status;
}

bool writeAll(int descriptor, std::span<const char> data) {
  while (!data.empty()) {
    const ssize_t written = ::write(descriptor, data.data(), data.size());
    if (written < 0 && errno == EINTR) {
      continue;
    }
    if (written <= 0) {
      return false;
    }
    data = data.subspan(static_cast<std::size_t>(written));
  }
  return true;
}

// Copies exactly `size` bytes from `source` with pread into `target`; nullopt when the source ends early or grows.
std::optional<std::string> copyAndHash(int source, std::uint64_t size, const fs::path& target) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open(2) takes the mode as its variadic third argument.
  const OwnedDescriptor out(::open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
  if (!out.valid()) {
    return std::nullopt;
  }
  QCryptographicHash hash(QCryptographicHash::Sha256);
  std::string buffer(kChunk, '\0');
  std::uint64_t offset = 0;
  while (offset < size) {
    const ssize_t count = ::pread(source, buffer.data(), buffer.size(), static_cast<off_t>(offset));
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count <= 0) {
      return std::nullopt;  // the source shrank
    }
    const auto chunk = static_cast<std::size_t>(count);
    if (offset + chunk > size || !writeAll(out.get(), std::span<const char>(buffer).first(chunk))) {
      return std::nullopt;  // the source grew past its size, or the write failed
    }
    hash.addData(QByteArrayView(buffer.data(), static_cast<qsizetype>(chunk)));
    offset += chunk;
  }
  char probe = 0;
  if (::pread(source, &probe, 1, static_cast<off_t>(size)) != 0 || ::fsync(out.get()) != 0) {
    return std::nullopt;  // still more bytes: the source is growing
  }
  return hash.result().toHex().toStdString();
}

}  // namespace

FdStager::FdStager(holonight_packages_application::ScratchRoots& roots, StagingLimits limits, FreeBytes free_bytes)
    : roots_(&roots), limits_(limits), free_bytes_(free_bytes ? std::move(free_bytes) : FreeBytes(statvfsFreeBytes)) {}

std::expected<StagedPackages, TransactionFailure> FdStager::stage(std::vector<StageInput> inputs) {
  if (inputs.empty() || inputs.size() > limits_.max_files) {
    return std::unexpected(failure(TransactionErrorCode::PackageFileInvalid));
  }
  std::vector<std::uint64_t> sizes;
  sizes.reserve(inputs.size());
  std::uint64_t total = 0;
  for (const StageInput& input : inputs) {
    const auto status = regularFile(input.descriptor.get());
    const auto size = status ? static_cast<std::uint64_t>(status->st_size) : 0U;
    if (!status || size > limits_.max_file_bytes || total + size > limits_.max_total_bytes) {
      return std::unexpected(failure(TransactionErrorCode::PackageFileInvalid, {input.name}));
    }
    sizes.push_back(size);
    total += size;
  }
  auto root = roots_->create();
  if (!root) {
    return std::unexpected(failure(TransactionErrorCode::InternalError));
  }
  const auto available = free_bytes_(*root);
  if (!available || *available < total + limits_.reserve_bytes) {
    roots_->remove(*root);
    return std::unexpected(failure(TransactionErrorCode::DiskSpace));
  }
  StagedPackages staged{.root = *root, .files = {}};
  for (std::size_t index = 0; index < inputs.size(); ++index) {
    StageInput& input = inputs[index];
    const fs::path target = *root / (std::to_string(index) + ".pkg");
    auto digest = copyAndHash(input.descriptor.get(), sizes[index], target);
    const auto after = regularFile(input.descriptor.get());
    input.descriptor.reset();
    if (!digest || !after || !std::cmp_equal(after->st_size, sizes[index])) {
      roots_->remove(*root);
      return std::unexpected(failure(TransactionErrorCode::PackageFileInvalid, {input.name}));
    }
    staged.files.push_back(StagedFile{.path = target, .sha256 = std::move(*digest), .size = sizes[index]});
  }
  return staged;
}

void FdStager::discard(const fs::path& root) noexcept { roots_->remove(root); }

}  // namespace holonight_helper
