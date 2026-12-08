#include "holonight_packages_persistence/artifact_store.h"

#include "holonight_packages_persistence/atomic_file.h"
#include "holonight_packages_persistence/state_locations.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <span>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace holonight_packages_persistence {
namespace {

using holonight_packages_domain::ArtifactFile;
using holonight_packages_domain::ArtifactRecord;
using holonight_packages_domain::BuildRef;

constexpr int kSchemaVersion = 1;
constexpr std::string_view kRecordName = "artifact.json";
constexpr std::size_t kReadChunk = std::size_t{64} * 1024;

QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }

std::optional<std::int64_t> integer(const QJsonValue& value) {
  static constexpr double kMaxExact = 9007199254740992.0;  // 2^53
  if (!value.isDouble()) {
    return std::nullopt;
  }
  const double number = value.toDouble();
  if (!std::isfinite(number) || std::trunc(number) != number || std::fabs(number) > kMaxExact) {
    return std::nullopt;
  }
  return static_cast<std::int64_t>(number);
}

std::optional<std::string> string(const QJsonObject& object, const char* key) {
  const QJsonValue value = object.value(QLatin1String(key));
  if (!value.isString()) {
    return std::nullopt;
  }
  return value.toString().toStdString();
}

bool validFileName(std::string_view name) {
  return !name.empty() && name != "." && name != ".." && name != kRecordName && !name.starts_with('.') &&
         !name.contains('/') && !name.contains('\0');
}

std::optional<ArtifactFile> fileFromJson(const QJsonValue& value) {
  if (!value.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = value.toObject();
  auto fileName = string(object, "file");
  auto pkgname = string(object, "pkgname");
  auto pkgbase = string(object, "pkgbase");
  auto version = string(object, "version");
  auto arch = string(object, "arch");
  auto sha256 = string(object, "sha256");
  const auto kindText = string(object, "kind");
  const auto size = integer(object.value(QLatin1String("size")));
  if (!fileName || !pkgname || !pkgbase || !version || !arch || !sha256 || !kindText || !size || *size < 0) {
    return std::nullopt;
  }
  const auto kind = holonight_packages_domain::parseOutputKind(*kindText);
  if (!kind) {
    return std::nullopt;
  }
  return ArtifactFile{
      .file_name = std::move(*fileName),
      .pkgname = std::move(*pkgname),
      .pkgbase = std::move(*pkgbase),
      .version = std::move(*version),
      .arch = std::move(*arch),
      .sha256 = std::move(*sha256),
      .kind = *kind,
      .size = static_cast<std::uint64_t>(*size),
  };
}

QByteArray recordToJson(const ArtifactRecord& record) {
  QJsonArray files;
  for (const ArtifactFile& file : record.files) {
    files.append(QJsonObject{
        {QStringLiteral("file"), text(file.file_name)},
        {QStringLiteral("pkgname"), text(file.pkgname)},
        {QStringLiteral("pkgbase"), text(file.pkgbase)},
        {QStringLiteral("version"), text(file.version)},
        {QStringLiteral("arch"), text(file.arch)},
        {QStringLiteral("sha256"), text(file.sha256)},
        {QStringLiteral("kind"), text(holonight_packages_domain::outputKindName(file.kind))},
        {QStringLiteral("size"), static_cast<double>(file.size)},
    });
  }
  const QJsonObject object{
      {QStringLiteral("schemaVersion"), kSchemaVersion},
      {QStringLiteral("build"), text(record.build)},
      {QStringLiteral("pkgbase"), text(record.pkgbase)},
      {QStringLiteral("commit"), text(record.commit)},
      {QStringLiteral("createdAt"), static_cast<double>(record.created_at)},
      {QStringLiteral("files"), files},
  };
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<ArtifactRecord> recordFromJson(const QByteArray& bytes) {
  QJsonParseError error{};
  const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    return std::nullopt;
  }
  const QJsonObject object = document.object();
  auto build = string(object, "build");
  auto pkgbase = string(object, "pkgbase");
  auto commit = string(object, "commit");
  const auto createdAt = integer(object.value(QLatin1String("createdAt")));
  const QJsonValue files = object.value(QLatin1String("files"));
  if (integer(object.value(QLatin1String("schemaVersion"))) != kSchemaVersion || !build || !pkgbase || !commit ||
      !createdAt || !files.isArray()) {
    return std::nullopt;
  }
  ArtifactRecord record{
      .build = std::move(*build),
      .pkgbase = std::move(*pkgbase),
      .commit = std::move(*commit),
      .created_at = *createdAt,
      .files = {},
  };
  for (const auto& item : files.toArray()) {
    auto file = fileFromJson(item);
    if (!file) {
      return std::nullopt;
    }
    record.files.push_back(std::move(*file));
  }
  return record;
}

// lstat that reports a regular file and its size; nullopt for anything else.
std::optional<std::uint64_t> regularFileSize(const std::filesystem::path& path) {
  struct stat status{};
  if (::lstat(path.c_str(), &status) != 0 || !S_ISREG(status.st_mode)) {
    return std::nullopt;
  }
  return static_cast<std::uint64_t>(status.st_size);
}

// The structural checks of a record against the store limits and the files on disk.
bool recordIsValid(const ArtifactRecord& record, const std::filesystem::path& directory, std::size_t filesMax) {
  if (!holonight_packages_domain::isValidBuildRef(record.build) ||
      !holonight_packages_domain::isValidBuildPackageName(record.pkgbase) ||
      !holonight_packages_domain::isValidCommitId(record.commit) || record.files.empty() ||
      record.files.size() > filesMax) {
    return false;
  }
  std::set<std::string> names;
  return std::ranges::all_of(record.files, [&](const ArtifactFile& file) {
    if (!validFileName(file.file_name) || !names.insert(file.file_name).second) {
      return false;
    }
    return regularFileSize(directory / file.file_name) == file.size;
  });
}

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

}  // namespace

std::optional<std::string> fileSha256(int descriptor) {
  QCryptographicHash hash(QCryptographicHash::Sha256);
  std::array<char, kReadChunk> buffer{};
  off_t offset = 0;
  for (;;) {
    const ssize_t count = ::pread(descriptor, buffer.data(), buffer.size(), offset);
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      return std::nullopt;
    }
    if (count == 0) {
      break;
    }
    hash.addData(QByteArrayView(buffer.data(), static_cast<qsizetype>(count)));
    offset += count;
  }
  return hash.result().toHex().toStdString();
}

ReadOnlyFile& ReadOnlyFile::operator=(ReadOnlyFile&& other) noexcept {
  if (this != &other) {
    if (descriptor_ >= 0) {
      ::close(descriptor_);
    }
    descriptor_ = std::exchange(other.descriptor_, -1);
  }
  return *this;
}

ReadOnlyFile::~ReadOnlyFile() {
  if (descriptor_ >= 0) {
    ::close(descriptor_);
  }
}

ArtifactStore::ArtifactStore(std::filesystem::path artifacts_dir, ArtifactStoreLimits limits)
    : artifacts_dir_(std::move(artifacts_dir)), limits_(limits) {}

std::expected<std::vector<ArtifactFile>, MoveInError> ArtifactStore::moveIn(
    const BuildRef& build, const std::vector<std::filesystem::path>& files) {
  if (!holonight_packages_domain::isValidBuildRef(build) || files.empty()) {
    return std::unexpected(MoveInError::Failed);
  }
  if (files.size() > limits_.files_max) {
    return std::unexpected(MoveInError::TooManyFiles);
  }
  std::uint64_t incoming = 0;
  std::set<std::string> names;
  for (const auto& file : files) {
    const auto size = regularFileSize(file);
    if (!size) {
      return std::unexpected(MoveInError::NotRegular);
    }
    if (!validFileName(file.filename().string()) || !names.insert(file.filename().string()).second) {
      return std::unexpected(MoveInError::Failed);
    }
    incoming += *size;
  }
  if (totalBytes() + incoming > limits_.total_max) {
    return std::unexpected(MoveInError::StoreFull);
  }
  const auto directory = directoryOf(build);
  if (!ensurePrivateDirectory(artifacts_dir_, directory)) {
    return std::unexpected(MoveInError::Failed);
  }
  std::vector<ArtifactFile> kept;
  for (const auto& file : files) {
    const auto target = directory / file.filename();
    if (::rename(file.c_str(), target.c_str()) != 0) {
      return std::unexpected(MoveInError::Failed);
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): open(2) is variadic.
    const Descriptor opened(::open(target.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    struct stat status{};
    if (opened.fd < 0 || ::fstat(opened.fd, &status) != 0 || !S_ISREG(status.st_mode) ||
        ::fchmod(opened.fd, 0600) != 0) {
      return std::unexpected(MoveInError::Failed);
    }
    auto digest = fileSha256(opened.fd);
    if (!digest) {
      return std::unexpected(MoveInError::Failed);
    }
    kept.push_back(ArtifactFile{
        .file_name = file.filename().string(),
        .pkgname = {},
        .pkgbase = {},
        .version = {},
        .arch = {},
        .sha256 = std::move(*digest),
        .kind = holonight_packages_domain::OutputKind::Regular,
        .size = static_cast<std::uint64_t>(status.st_size),
    });
  }
  return kept;
}

std::expected<void, std::string> ArtifactStore::commit(const ArtifactRecord& record) const {
  const auto directory = directoryOf(record.build);
  if (!recordIsValid(record, directory, limits_.files_max)) {
    return std::unexpected(std::string("invalid artifact record"));
  }
  const QByteArray json = recordToJson(record);
  return writeFileAtomically(directory / kRecordName, ".artifact-", std::span<const char>(json.data(), json.size()),
                             {});
}

std::optional<ArtifactRecord> ArtifactStore::load(const BuildRef& build) const {
  if (!holonight_packages_domain::isValidBuildRef(build)) {
    return std::nullopt;
  }
  const auto directory = directoryOf(build);
  QFile file(QString::fromStdString((directory / kRecordName).string()));
  if (!file.open(QIODevice::ReadOnly) || std::cmp_greater(file.size(), limits_.record_file_max)) {
    return std::nullopt;
  }
  auto record = recordFromJson(file.read(static_cast<qint64>(limits_.record_file_max)));
  if (!record || record->build != build || !recordIsValid(*record, directory, limits_.files_max)) {
    return std::nullopt;
  }
  return record;
}

std::vector<ArtifactRecord> ArtifactStore::list() const {
  std::vector<ArtifactRecord> records;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(artifacts_dir_, error)) {
    if (auto record = load(entry.path().filename().string())) {
      records.push_back(std::move(*record));
    }
  }
  std::ranges::sort(records, [](const ArtifactRecord& left, const ArtifactRecord& right) {
    return left.created_at != right.created_at ? left.created_at < right.created_at : left.build < right.build;
  });
  return records;
}

std::uint64_t ArtifactStore::totalBytes() const {
  std::uint64_t total = 0;
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(artifacts_dir_, error);
       !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
    if (const auto size = regularFileSize(it->path())) {
      total += *size;
    }
  }
  return total;
}

bool ArtifactStore::expired(const holonight_packages_domain::ArtifactRecord& record, std::int64_t now) const {
  return now - record.created_at > limits_.lifetime.count();
}

std::vector<BuildRef> ArtifactStore::sweep(std::int64_t now, const std::set<BuildRef>& keep) {
  std::vector<BuildRef> removed;
  std::error_code error;
  std::vector<std::filesystem::path> directories;
  for (const auto& entry : std::filesystem::directory_iterator(artifacts_dir_, error)) {
    if (entry.is_directory(error) && !entry.is_symlink(error) &&
        holonight_packages_domain::isValidBuildRef(entry.path().filename().string())) {
      directories.push_back(entry.path());
    }
  }
  for (const auto& directory : directories) {
    const BuildRef build = directory.filename().string();
    const auto record = load(build);
    const bool expired = record && this->expired(*record, now) && !keep.contains(build);
    const bool orphan = !record && !keep.contains(build);
    if ((expired || orphan) && discard(build)) {
      removed.push_back(build);
    }
  }
  std::ranges::sort(removed);
  return removed;
}

bool ArtifactStore::discard(const BuildRef& build) const {
  if (!holonight_packages_domain::isValidBuildRef(build)) {
    return false;
  }
  std::error_code error;
  return std::filesystem::remove_all(directoryOf(build), error) > 0 && !error;
}

std::expected<ReadOnlyFile, std::string> ArtifactStore::open(const BuildRef& build,
                                                             const std::string& file_name) const {
  const auto record = load(build);
  if (!record) {
    return std::unexpected(std::string("no artifact for this build"));
  }
  const auto found = std::ranges::find(record->files, file_name, &ArtifactFile::file_name);
  if (found == record->files.end()) {
    return std::unexpected(std::string("no such artifact file"));
  }
  const auto path = directoryOf(build) / file_name;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg): open(2) is variadic.
  ReadOnlyFile file(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
  struct stat status{};
  if (file.descriptor() < 0 || ::fstat(file.descriptor(), &status) != 0 || !S_ISREG(status.st_mode) ||
      std::cmp_not_equal(status.st_size, found->size)) {
    return std::unexpected("cannot open " + path.string());
  }
  return file;
}

}  // namespace holonight_packages_persistence
