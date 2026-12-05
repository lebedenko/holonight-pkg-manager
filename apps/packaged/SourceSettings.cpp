#include "SourceSettings.h"

#include "PackagedConfig.h"

#include <QString>
#include <QStringList>
#include <QtLogging>

#include <utility>

SourceSettings::SourceSettings(std::optional<std::filesystem::path> config, std::chrono::milliseconds debounce,
                               QObject* parent)
    : QObject(parent), config_(std::move(config)), aur_enabled_(std::make_shared<std::atomic<bool>>(true)) {
  if (config_.has_value()) {
    const QString path = QString::fromStdString(config_->string());
    watcher_ = std::make_unique<holonight_packages_application::UpdatePathWatcher>([path] { return QStringList{path}; },
                                                                                   debounce);
    connect(watcher_.get(), &holonight_packages_application::UpdatePathWatcher::reconciled, this,
            &SourceSettings::reload);
  }
  std::string warning;
  aur_enabled_->store(packaged_config::aurEnabled(config_, &warning));
  if (!warning.empty()) {
    qWarning().noquote() << "holonight-packaged:" << QString::fromStdString(warning);
  }
  last_warning_ = warning;
}

void SourceSettings::start() {
  if (watcher_) {
    watcher_->start();
  }
}

std::function<bool()> SourceSettings::aurEnabledSnapshot() const {
  return [flag = aur_enabled_] { return flag->load(); };
}

std::function<bool()> SourceSettings::aurEnabledProbe() const {
  return [config = config_] { return packaged_config::aurEnabled(config); };
}

void SourceSettings::reload() {
  std::string warning;
  const bool enabled = packaged_config::aurEnabled(config_, &warning);
  if (!warning.empty() && warning != last_warning_) {  // once per distinct text
    qWarning().noquote() << "holonight-packaged:" << QString::fromStdString(warning);
  }
  last_warning_ = warning;
  if (aur_enabled_->exchange(enabled) != enabled) {
    emit changed();
  }
}
