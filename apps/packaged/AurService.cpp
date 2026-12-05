#include "AurService.h"

#include <QDebug>
#include <QMetaObject>
#include <QtLogging>

#include <utility>

using holonight_packages_aur::AurEngine;
using holonight_packages_aur::AurSource;
using holonight_packages_aur::LookupReport;

AurService::AurService(AurServiceOptions options, QObject* parent)
    : QObject(parent),
      enabled_(options.engine.lookup.enabled),
      engine_(new AurEngine(std::move(options.engine))),  // NOLINT(cppcoreguidelines-owning-memory): see ~
      source_(std::make_shared<AurSource>(engine_, std::move(options.enabled), &reply_relay_, enabled_)) {
  thread_.setObjectName(QStringLiteral("aur"));
  engine_->moveToThread(&thread_);
  connect(engine_, &AurEngine::lookupFinished, this, [this](const LookupReport& report) {
    // Counts and the failure text only; never package data (DESIGN 9).
    if (report.detail.empty()) {
      qInfo().noquote() << "AUR lookup:" << (report.wrote ? "status written" : "status unchanged");
    } else {
      qInfo().noquote() << "AUR lookup:" << QString::fromStdString(report.detail);
    }
    publish(report);
    emit lookupFinished(report);
  });
  connect(engine_, &AurEngine::storedLoaded, this, &AurService::publish);
  connect(engine_, &AurEngine::reevaluated, this, [this](const LookupReport& report) {
    qInfo().noquote() << "AUR status:" << QString::fromStdString(report.detail);
    publish(report);
    emit reevaluated(report);
  });
  thread_.start();
}

AurService::~AurService() {
  thread_.requestInterruption();
  // Delete the engine on its own thread (its client aborts a request in flight), then join. Replies still pending are
  // not sent.
  QMetaObject::invokeMethod(
      engine_, [engine = engine_] { delete engine; },  // NOLINT(cppcoreguidelines-owning-memory)
      Qt::BlockingQueuedConnection);
  thread_.quit();
  thread_.wait();
}

void AurService::onCheckStarted() { QMetaObject::invokeMethod(engine_, &AurEngine::runLookup, Qt::QueuedConnection); }

void AurService::onLocalPackagesChanged() {
  QMetaObject::invokeMethod(engine_, &AurEngine::reevaluate, Qt::QueuedConnection);
}

void AurService::publishStored() {
  if (enabled_ && !enabled_()) {
    emit externalUpdatesChanged({});
    return;
  }
  QMetaObject::invokeMethod(engine_, &AurEngine::loadStored, Qt::QueuedConnection);
}

void AurService::publish(const LookupReport& report) {
  QMap<QString, uint> counts;
  for (const auto& [source, count] : report.external_updates) {
    counts.insert(QString::fromStdString(source), count);
  }
  emit externalUpdatesChanged(enabled_ && !enabled_() ? QMap<QString, uint>{} : counts);
}
