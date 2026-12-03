#include "ArchNewsService.h"

#include <QDebug>
#include <QMetaObject>
#include <QtLogging>

#include <utility>

using holonight_packages_backends::ArchNewsFetcher;
using holonight_packages_backends::NewsFetchOutcome;
using holonight_packages_backends::NewsFetchResult;

namespace {

const char* outcomeName(NewsFetchOutcome outcome) {
  switch (outcome) {
    case NewsFetchOutcome::Disabled:
      return "disabled";
    case NewsFetchOutcome::Updated:
      return "updated";
    case NewsFetchOutcome::NotModified:
      return "not modified";
    case NewsFetchOutcome::Failed:
      return "failed";
  }
  return "unknown";
}

}  // namespace

ArchNewsService::ArchNewsService(holonight_packages_backends::ArchNewsOptions options, QObject* parent)
    : QObject(parent),
      fetcher_(new ArchNewsFetcher(std::move(options))) {  // NOLINT(cppcoreguidelines-owning-memory): see ~
  thread_.setObjectName(QStringLiteral("arch-news"));
  fetcher_->moveToThread(&thread_);
  connect(fetcher_, &ArchNewsFetcher::finished, this, [this](const NewsFetchResult& result) {
    // The outcome and the failure text only; never item text (DESIGN 5.6).
    if (result.detail.empty()) {
      qInfo().noquote() << "Arch News fetch:" << outcomeName(result.outcome);
    } else {
      qInfo().noquote() << "Arch News fetch:" << outcomeName(result.outcome) << QString::fromStdString(result.detail);
    }
    emit fetchFinished(result);
  });
  thread_.start();
}

ArchNewsService::~ArchNewsService() {
  thread_.requestInterruption();
  // Delete the fetcher on its own thread (its destructor aborts a request in flight), then join.
  QMetaObject::invokeMethod(
      fetcher_, [fetcher = fetcher_] { delete fetcher; },  // NOLINT(cppcoreguidelines-owning-memory)
      Qt::BlockingQueuedConnection);
  thread_.quit();
  thread_.wait();
}

void ArchNewsService::onCheckStarted() {
  QMetaObject::invokeMethod(fetcher_, &ArchNewsFetcher::fetch, Qt::QueuedConnection);
}
