#pragma once

#include "holonight_packages_backends/arch_news_fetcher.h"

#include <QObject>
#include <QThread>

// arch-news-matching (DESIGN 5.6, 7): runs the Arch News fetch of holonight-packaged on its own thread, one fetch per
// started update check. The fetcher, its network manager, its timer, the setting read, the cache load and the atomic
// write all live on that thread, so D-Bus calls on the main thread are never blocked (REQ-NF-005), and the update
// check never waits for news (REQ-F-006).
class ArchNewsService : public QObject {
  Q_OBJECT

 public:
  explicit ArchNewsService(holonight_packages_backends::ArchNewsOptions options, QObject* parent = nullptr);
  ~ArchNewsService() override;  // aborts a fetch in flight and joins the thread
  ArchNewsService(const ArchNewsService&) = delete;
  ArchNewsService& operator=(const ArchNewsService&) = delete;
  ArchNewsService(ArchNewsService&&) = delete;
  ArchNewsService& operator=(ArchNewsService&&) = delete;

 public slots:
  // Connected to UpdateCheckService::checkStarted. Queues one turn on the worker.
  void onCheckStarted();

 signals:
  void fetchFinished(const holonight_packages_backends::NewsFetchResult& result);  // on this object's thread

 private:
  QThread thread_;
  holonight_packages_backends::ArchNewsFetcher* fetcher_;  // lives on thread_; deleted there
};
