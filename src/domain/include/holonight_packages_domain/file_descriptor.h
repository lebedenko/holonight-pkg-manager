#pragma once

// aur-build-workflow DESIGN 4.1: a read-only file descriptor that the GUI holds for a built package file. Move-only,
// closed on destruction; LocalPackage shares it, so a retried plan can send it again. Qt-free.
namespace holonight_packages_domain {

class FileDescriptor {
 public:
  FileDescriptor() = default;
  explicit FileDescriptor(int descriptor) noexcept : descriptor_(descriptor) {}
  FileDescriptor(const FileDescriptor&) = delete;
  FileDescriptor& operator=(const FileDescriptor&) = delete;
  FileDescriptor(FileDescriptor&& other) noexcept;
  FileDescriptor& operator=(FileDescriptor&& other) noexcept;
  ~FileDescriptor();

  [[nodiscard]] int get() const noexcept { return descriptor_; }
  [[nodiscard]] bool valid() const noexcept { return descriptor_ >= 0; }

 private:
  void close() noexcept;

  int descriptor_ = -1;
};

}  // namespace holonight_packages_domain
