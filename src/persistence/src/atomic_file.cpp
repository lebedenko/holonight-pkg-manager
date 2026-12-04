#include "holonight_packages_persistence/atomic_file.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <system_error>
#include <unistd.h>

namespace holonight_packages_persistence {
namespace {

// Closes on scope exit.
struct Descriptor {
  int fd = -1;
  explicit Descriptor(int value) : fd(value) {}
  Descriptor(const Descriptor&) = delete;
  Descriptor& operator=(const Descriptor&) = delete;
  Descriptor(Descriptor&&) = delete;
  Descriptor& operator=(Descriptor&&) = delete;
  ~Descriptor() {
    if (fd >= 0) {
      ::close(fd);
    }
  }
};

std::string describe(const std::string& what, const std::filesystem::path& path, int error) {
  return what + " " + path.string() + ": " + std::strerror(error);
}

}  // namespace

std::expected<void, std::string> writeFileAtomically(const std::filesystem::path& file,
                                                     std::string_view temporary_prefix, std::span<const char> bytes,
                                                     const std::function<bool()>& before_rename) {
  const std::filesystem::path directory = file.parent_path().empty() ? std::filesystem::path(".") : file.parent_path();
  std::error_code fs_error;
  const bool created = std::filesystem::create_directories(directory, fs_error);
  if (fs_error) {
    return std::unexpected("cannot create " + directory.string() + ": " + fs_error.message());
  }
  if (created) {
    std::filesystem::permissions(directory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace,
                                 fs_error);
  }

  std::string pattern = (directory / (std::string(temporary_prefix) + "XXXXXX")).string();
  const Descriptor temporary(::mkstemp(pattern.data()));
  if (temporary.fd < 0) {
    return std::unexpected(describe("cannot create a temporary file in", directory, errno));
  }
  const std::filesystem::path temporary_path(pattern);
  const auto fail = [&temporary_path](std::string message) -> std::expected<void, std::string> {
    std::error_code ignored;
    std::filesystem::remove(temporary_path, ignored);
    return std::unexpected(std::move(message));
  };

  std::span<const char> pending = bytes;
  while (!pending.empty()) {
    const ssize_t result = ::write(temporary.fd, pending.data(), pending.size());
    if (result < 0) {
      if (errno == EINTR) {
        continue;
      }
      return fail(describe("cannot write", temporary_path, errno));
    }
    pending = pending.subspan(static_cast<std::size_t>(result));
  }
  if (::fsync(temporary.fd) != 0) {
    return fail(describe("cannot sync", temporary_path, errno));
  }
  if (before_rename && !before_rename()) {
    return fail("injected failure before rename");
  }
  if (::rename(temporary_path.c_str(), file.c_str()) != 0) {
    return fail(describe("cannot rename onto", file, errno));
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): open(2) is variadic.
  const Descriptor directory_descriptor(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  if (directory_descriptor.fd >= 0) {
    (void)::fsync(directory_descriptor.fd);
  }
  return {};
}

}  // namespace holonight_packages_persistence
