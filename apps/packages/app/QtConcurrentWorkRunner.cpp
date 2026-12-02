#include "QtConcurrentWorkRunner.h"

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

QtConcurrentWorkRunner::QtConcurrentWorkRunner(QObject* parent) : QObject(parent) {}

void QtConcurrentWorkRunner::run(std::function<void()> work, std::function<void()> done) {
  auto* watcher = new QFutureWatcher<void>(this);
  connect(watcher, &QFutureWatcher<void>::finished, this, [watcher, done = std::move(done)] {
    watcher->deleteLater();
    if (done) {
      done();
    }
  });
  watcher->setFuture(QtConcurrent::run([work = std::move(work)] {
    if (work) {
      work();
    }
  }));
}
