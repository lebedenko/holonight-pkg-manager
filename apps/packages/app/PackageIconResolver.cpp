#include "PackageIconResolver.h"

#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QPixmapCache>
#include <QSettings>
#include <QtConcurrentRun>

#include <AppStreamQt/component.h>
#include <AppStreamQt/icon.h>
#include <AppStreamQt/pool.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <holonight_images/image.h>
#include <holonight_images/svg.h>

namespace {

QUrl imageSource(const QImage& image) {
  if (image.isNull()) {
    return {};
  }
  QByteArray bytes;
  QBuffer buffer(&bytes);
  if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
    return {};
  }
  return {QStringLiteral("data:image/png;base64,") + QString::fromLatin1(bytes.toBase64())};
}

QUrl readableImage(const QString& path) {
  if (!QDir::isAbsolutePath(path) || !QFileInfo(path).isFile()) {
    return {};
  }
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.isSequential()) {
    return {};
  }
  static constexpr HolonightImages::Limits limits{
      .inputBytes = 16 * 1024 * 1024,
      .sourcePixels = 16000000,
      .sourceExtent = 8192,
      .decodedBytes = 64 * 1024 * 1024,
      .metadataBytes = 1024 * 1024,
      .tiffMetadataBytes = 4 * 1024 * 1024,
      .metadataRecords = 1024,
  };
  const std::atomic_bool cancelled{false};
  if (QFileInfo(path).suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
    const auto source = HolonightImages::loadSvg(file, limits.inputBytes, cancelled);
    if (source.outcome != HolonightImages::Outcome::Success) {
      return {};
    }
    return imageSource(HolonightImages::rasterizeSvg(
                           source.bytes, {.bound = QSize(64, 64), .outputBytes = limits.decodedBytes}, cancelled)
                           .image);
  }
  return imageSource(HolonightImages::decode(file, {.limits = limits, .bound = QSize(64, 64)}, cancelled).image);
}

using Candidates = QHash<QString, QList<PackageIcon>>;

PackageIcon desktopIcon(const QString& path) {
  QSettings entry(path, QSettings::IniFormat);
  entry.beginGroup(QStringLiteral("Desktop Entry"));
  if (entry.value(QStringLiteral("Type")).toString() != QStringLiteral("Application") ||
      entry.value(QStringLiteral("Hidden"), false).toBool()) {
    return {};
  }
  const QString value = entry.value(QStringLiteral("Icon")).toString();
  return QDir::isAbsolutePath(value) ? PackageIcon{.name = {}, .source = readableImage(value)}
                                     : PackageIcon{.name = value, .source = {}};
}

Candidates installedIcons(const std::vector<holonight_packages_domain::Package>& packages) {
  Candidates result;
  for (const auto& package : packages) {
    auto paths = package.desktopEntryPaths;
    const QString name = QString::fromStdString(package.name);
    std::ranges::sort(paths, [&name](const auto& left, const auto& right) {
      const auto noDisplay = [](const auto& path) {
        QSettings entry(QString::fromStdString(path), QSettings::IniFormat);
        return entry.value(QStringLiteral("Desktop Entry/NoDisplay"), false).toBool();
      };
      if (noDisplay(left) != noDisplay(right)) {
        return !noDisplay(left);
      }
      const auto preferred = [&name](const auto& path) {
        return QFileInfo(QString::fromStdString(path)).completeBaseName() == name;
      };
      if (preferred(left) != preferred(right)) {
        return preferred(left);
      }
      return left < right;
    });
    for (const auto& path : paths) {
      const auto icon = desktopIcon(QString::fromStdString(path));
      if (!icon.name.isEmpty() || !icon.source.isEmpty()) {
        result[name].append(icon);
      }
    }
  }

  return result;
}

Candidates catalogIcons(const QString& catalogDirectory) {
  Candidates result;
  AppStream::Pool pool;
  pool.setFlags(AppStream::Pool::FlagLoadOsCatalog);
  if (!catalogDirectory.isNull()) {
    pool.setLoadStdDataLocations(false);
    pool.addExtraDataLocation(catalogDirectory, AppStream::Metadata::FormatStyleCatalog);
    pool.overrideCacheLocations(catalogDirectory + QStringLiteral("/cache"),
                                catalogDirectory + QStringLiteral("/cache"));
  }
  // A partially readable catalog is still useful; absent/broken data is a silent fallback.
  pool.load();
  auto components = pool.components().toList();
  std::ranges::sort(components, [](const auto& left, const auto& right) {
    const bool left_desktop = left.kind() == AppStream::Component::KindDesktopApp;
    const bool right_desktop = right.kind() == AppStream::Component::KindDesktopApp;
    if (left_desktop != right_desktop) {
      return left_desktop;
    }
    return left.id() == right.id() ? left.dataId() < right.dataId() : left.id() < right.id();
  });
  for (const auto& component : components) {
    const auto package_names = component.packageNames();
    const auto component_icons = component.icons();
    if (package_names.isEmpty() || component_icons.isEmpty()) {
      continue;
    }
    QList<PackageIcon> icons;
    for (const auto& candidate : component_icons) {
      if (candidate.kind() == AppStream::Icon::KindStock) {
        icons.append({.name = candidate.name(), .source = {}});
      }
    }
    for (const auto& candidate : component_icons) {
      if (candidate.kind() == AppStream::Icon::KindCached || candidate.kind() == AppStream::Icon::KindLocal) {
        icons.append({.name = {}, .source = readableImage(candidate.filename())});
      }
    }
    for (const auto& name : package_names) {
      result[name].append(icons);
    }
  }
  return result;
}

}  // namespace

PackageIconResolver::PackageIconResolver(QObject* parent, QString catalogDirectory)
    : QObject(parent), catalog_directory_(std::move(catalogDirectory)) {
  QImageReader::setAllocationLimit(64);
  slice_timer_.setSingleShot(true);
  connect(&slice_timer_, &QTimer::timeout, this, &PackageIconResolver::resolveSlice);
  connect(&watcher_, &QFutureWatcher<LoadedIcons>::finished, this, [this] {
    loading_ = false;
    LoadedIcons loaded = watcher_.future().takeResult();
    if (pending_) {
      pending_ = false;
      reload();
      return;
    }
    resolution_.emplace();
    resolution_->loaded = std::move(loaded);
    resolution_->package = resolution_->loaded.installed.cbegin();
    slice_timer_.start();
  });
  reload();
}

PackageIconResolver::~PackageIconResolver() { watcher_.waitForFinished(); }

void PackageIconResolver::setInstalledPackages(const std::vector<holonight_packages_domain::Package>& packages) {
  packages_ = packages;
  reload();
}

PackageIcon PackageIconResolver::icon(const QString& package, bool allowCatalog) const {
  auto installed = icons_.installed.value(package);
  if (!installed.source.isEmpty()) {
    return installed;
  }
  return allowCatalog ? icons_.catalog.value(package) : PackageIcon{};
}

void PackageIconResolver::reload() {
  if (loading_) {
    pending_ = true;
    return;
  }
  slice_timer_.stop();
  resolution_.reset();
  loading_ = true;
  watcher_.setFuture(QtConcurrent::run([packages = packages_, directory = catalog_directory_] {
    try {
      return load(packages, directory);
    } catch (const std::exception&) {
      return LoadedIcons{};
    }
  }));
}

QUrl PackageIconResolver::Resolution::themedSource(const QString& name) {
  const auto cached = themed.constFind(name);
  if (cached != themed.cend()) {
    return cached.value();
  }
  if (themed.isEmpty()) {
    // Replaced icons can retain the same path, timestamp, and file size.
    QIcon::setThemeSearchPaths(QIcon::themeSearchPaths());
    QPixmapCache::clear();
  }
  // Theme machinery and pixmaps belong to the GUI thread.
  return themed.insert(name, imageSource(QIcon::fromTheme(name).pixmap(64, 64).toImage())).value();
}

void PackageIconResolver::resolveSlice() {
  constexpr auto timeBudget = std::chrono::milliseconds(4);
  constexpr int attemptBudget = 32;
  QElapsedTimer elapsed;
  elapsed.start();
  auto& state = *resolution_;
  for (int attempt = 0; attempt < attemptBudget && elapsed.durationElapsed() < timeBudget;) {
    const auto& candidates = state.catalog ? state.loaded.catalog : state.loaded.installed;
    if (state.package == candidates.cend()) {
      if (state.catalog) {
        std::swap(icons_, state.resolved);
        resolution_.reset();
        emit iconsChanged();
        return;
      }
      state.catalog = true;
      state.package = state.loaded.catalog.cbegin();
      continue;
    }

    const auto& choices = state.package.value();
    if (state.candidate < choices.size()) {
      auto icon = choices.at(state.candidate++);
      if (!icon.name.isEmpty()) {
        icon.source = state.themedSource(icon.name);
      }
      if (!icon.source.isEmpty()) {
        auto& resolved = state.catalog ? state.resolved.catalog : state.resolved.installed;
        resolved.insert(state.package.key(), std::move(icon));
        state.candidate = choices.size();
      }
    }

    if (state.candidate == choices.size()) {
      ++state.package;
      state.candidate = 0;
    }
    ++attempt;
  }
  slice_timer_.start();
}

PackageIconResolver::LoadedIcons PackageIconResolver::load(
    const std::vector<holonight_packages_domain::Package>& packages, const QString& catalogDirectory) {
  return {.installed = installedIcons(packages), .catalog = catalogIcons(catalogDirectory)};
}

bool PackageIconResolver::isOfficialRepository(std::string_view repository) {
  static constexpr std::array<std::string_view, 9> repositories{
      "core",         "extra",         "multilib",         "core-testing", "extra-testing", "multilib-testing",
      "core-staging", "extra-staging", "multilib-staging",
  };
  return std::ranges::find(repositories, repository) != repositories.end();
}
