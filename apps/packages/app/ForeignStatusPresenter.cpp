#include "ForeignStatusPresenter.h"

#include "LinkOpener.h"
#include "PackageSettings.h"
#include "SourceListModel.h"
#include "holonight_packages_application/update_path_watcher.h"

#include <QDateTime>
#include <QLocale>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurLinkTemplate;

namespace {

constexpr std::string_view kAurId = "aur";

QString qs(const std::string& text) { return QString::fromStdString(text); }

QString localDate(std::int64_t unix_seconds) {
  return QLocale().toString(QDateTime::fromSecsSinceEpoch(unix_seconds).date(), QLocale::ShortFormat);
}

QString localDateTime(std::int64_t unix_seconds) {
  return QLocale().toString(QDateTime::fromSecsSinceEpoch(unix_seconds), QLocale::ShortFormat);
}

QString classificationText(AurClassification classification, const AurEntry& entry, const QString& local_version) {
  switch (classification) {
    case AurClassification::AurUpdate:
      return QStringLiteral("Update available %1 → %2").arg(local_version, qs(entry.aur_version));
    case AurClassification::UpToDate:
      return QStringLiteral("Up to date");
    case AurClassification::InstalledNewer:
      return QStringLiteral("Installed version newer");
    case AurClassification::Development:
      return QStringLiteral("Development package, not compared");
    case AurClassification::NotFound:
      return QStringLiteral("Not found in AUR");
  }
  return {};
}

QString substitute(QString url, const AurEntry& entry) {
  const std::string& base = entry.package_base.empty() ? entry.name : entry.package_base;
  url.replace(QStringLiteral("{name}"), QString::fromLatin1(QByteArray::fromStdString(entry.name).toPercentEncoding()));
  url.replace(QStringLiteral("{base}"), QString::fromLatin1(QByteArray::fromStdString(base).toPercentEncoding()));
  return url;
}

}  // namespace

ForeignStatusPresenter::ForeignStatusPresenter(SourceListModel* sources, QObject* parent)
    : QObject(parent), sources_(sources) {
  if (sources_) {
    connect(sources_, &SourceListModel::sourcesChanged, this, &ForeignStatusPresenter::changed);
  }
}

ForeignStatusPresenter::~ForeignStatusPresenter() = default;

void ForeignStatusPresenter::watchSettings(const std::optional<std::filesystem::path>& config) {
  settings_watcher_.reset();
  const auto reload = [this, config] { setAurEnabled(packaged_config::aurEnabled(config)); };
  reload();
  if (config) {
    const auto path = QString::fromStdString(config->string());
    settings_watcher_ = std::make_unique<holonight_packages_application::UpdatePathWatcher>(
        [path] { return QStringList{path}; }, std::chrono::milliseconds{200});
    connect(settings_watcher_.get(), &holonight_packages_application::UpdatePathWatcher::reconciled, this, reload);
    settings_watcher_->start();
  }
}

void ForeignStatusPresenter::setAurEnabled(bool enabled) {
  if (std::exchange(aur_enabled_, enabled) != enabled) {
    emit changed();
  }
}

void ForeignStatusPresenter::setStatus(std::optional<holonight_packages_domain::AurStatus> status) {
  if (status == status_) {
    return;
  }
  status_ = std::move(status);
  emit changed();
}

const AurEntry* ForeignStatusPresenter::entry(const QString& name) const {
  if (!status_) {
    return nullptr;
  }
  const std::string key = name.toStdString();
  const auto found = std::ranges::find(status_->entries, key, &AurEntry::name);
  return found == status_->entries.end() ? nullptr : &*found;
}

QString ForeignStatusPresenter::unavailableReason() const {
  if (!aur_enabled_) {
    return tr("AUR is disabled");
  }
  if (!sources_) {
    return {};
  }
  const auto aur = sources_->find(kAurId);
  return aur && !aur->available ? qs(aur->unavailable_reason) : QString();
}

QString ForeignStatusPresenter::originLabel(const QString& name) const {
  if (!unavailableReason().isEmpty()) {
    return QStringLiteral("Foreign");
  }
  const AurEntry* found = entry(name);
  if (found == nullptr || !found->classification || *found->classification == AurClassification::NotFound) {
    return QStringLiteral("Foreign");
  }
  return QStringLiteral("AUR");
}

QVariantMap ForeignStatusPresenter::status(const QString& name, const QString& local_version) const {
  QVariantMap map{
      {QStringLiteral("originLabel"), originLabel(name)},
      {QStringLiteral("stale"), false},
  };
  if (const QString reason = unavailableReason(); !reason.isEmpty()) {
    map.insert(QStringLiteral("statusText"), reason);  // "AUR is disabled"
    return map;
  }
  const AurEntry* found = entry(name);
  if (found == nullptr || !found->classification) {
    map.insert(QStringLiteral("statusText"), found != nullptr && !found->last_error.empty()
                                                 ? QStringLiteral("Not checked: %1").arg(qs(found->last_error))
                                                 : QStringLiteral("Not checked yet"));
    return map;
  }
  const AurClassification classification = *found->classification;
  const bool version_changed = !found->installed_version.empty() && !local_version.isEmpty() &&
                               qs(found->installed_version) != local_version &&
                               classification != AurClassification::NotFound;
  map.insert(QStringLiteral("statusText"), version_changed
                                               ? QStringLiteral("Installed version changed since the last lookup")
                                               : classificationText(classification, *found, local_version));
  const bool stale = !found->last_error.empty();
  map.insert(QStringLiteral("stale"), stale);
  if (found->last_lookup_at > 0) {
    map.insert(QStringLiteral("lastCheckedText"),
               stale ? QStringLiteral("Last checked: %1 (may be out of date: %2)")
                           .arg(localDateTime(found->last_lookup_at), qs(found->last_error))
                     : QStringLiteral("Last checked: %1").arg(localDateTime(found->last_lookup_at)));
  }
  if (classification == AurClassification::NotFound) {
    return map;
  }
  map.insert(QStringLiteral("maintainerText"), found->maintainer
                                                   ? QStringLiteral("Maintainer: %1").arg(qs(*found->maintainer))
                                                   : QStringLiteral("Orphan"));
  if (found->out_of_date) {
    map.insert(QStringLiteral("outOfDateText"),
               QStringLiteral("Out of date since %1").arg(localDate(*found->out_of_date)));
  }
  QVariantList links;
  for (const AurLinkTemplate& link : status_->link_templates) {
    const QString url = substitute(qs(link.url), *found);
    if (LinkOpener::isOpenable(QUrl(url, QUrl::StrictMode))) {
      links.push_back(QVariantMap{{QStringLiteral("label"), qs(link.label)}, {QStringLiteral("url"), url}});
    }
  }
  map.insert(QStringLiteral("links"), links);
  return map;
}
