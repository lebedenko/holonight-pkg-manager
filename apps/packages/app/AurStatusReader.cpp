#include "AurStatusReader.h"

#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <QtConcurrentRun>

#include <utility>

AurStatusReader::AurStatusReader(std::shared_ptr<const holonight_packages_domain::AurStatusStore> store,
                                 std::filesystem::path file, std::chrono::milliseconds debounce, QObject* parent)
    : QObject(parent), store_(std::move(store)), file_(std::move(file)) {
  connect(&read_watcher_, &QFutureWatcher<Status>::finished, this, &AurStatusReader::onReadFinished);
  debounce_.setSingleShot(true);
  debounce_.setInterval(debounce);
  connect(&debounce_, &QTimer::timeout, this, &AurStatusReader::readNow);
  connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, &AurStatusReader::onFilesystemChanged);
  connect(&watcher_, &QFileSystemWatcher::fileChanged, this, &AurStatusReader::onFilesystemChanged);
}

void AurStatusReader::start() { readNow(); }

// The file is replaced by rename, so the directory watch is what fires; the nearest existing ancestor is watched until
// the directory exists (the SnapshotFileReader rule).
void AurStatusReader::armWatcher() {
  if (file_.empty()) {
    return;
  }
  QStringList desired;
  const QFileInfo file(QString::fromStdString(file_.string()));
  if (file.exists()) {
    desired.push_back(file.absoluteFilePath());
  }
  QDir ancestor = file.absoluteDir();
  while (!ancestor.exists()) {
    const QDir parent = QFileInfo(ancestor.absolutePath()).absoluteDir();
    if (parent.absolutePath() == ancestor.absolutePath()) {
      break;
    }
    ancestor = parent;
  }
  if (ancestor.exists()) {
    desired.push_back(ancestor.absolutePath());
  }
  const QStringList watched = watcher_.directories() + watcher_.files();
  for (const QString& path : watched) {
    if (!desired.contains(path)) {
      watcher_.removePath(path);
    }
  }
  for (const QString& path : desired) {
    if (!watched.contains(path)) {
      watcher_.addPath(path);
    }
  }
}

void AurStatusReader::onFilesystemChanged() {
  superseded_ = reading_;
  debounce_.start();
}

void AurStatusReader::readNow() {
  debounce_.stop();
  armWatcher();
  if (reading_) {
    superseded_ = true;
    return;
  }
  reading_ = true;
  read_watcher_.setFuture(QtConcurrent::run([store = store_] -> Status {
    auto loaded = store->load();
    if (loaded && loaded->state == holonight_packages_domain::AurFileState::Valid) {
      return std::move(loaded->status);
    }
    return std::nullopt;  // absent, invalid or unreadable: no status
  }));
}

void AurStatusReader::onReadFinished() {
  reading_ = false;
  if (std::exchange(superseded_, false)) {
    if (!debounce_.isActive()) {
      readNow();
    }
    return;
  }
  auto loaded = read_watcher_.future().takeResult();
  if (latest_ == loaded) {
    return;
  }
  latest_ = std::move(loaded);
  emit statusChanged();
}
